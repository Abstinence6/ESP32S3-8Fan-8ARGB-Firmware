#include "LightMqtt.h"
#include "LightPins.h"
#include "C6PinConfig.h"
#include "C6Ota.h"

namespace lightnet {
namespace {
void zoneTopic(char (&topic)[90], const char* base, unsigned channel, const char* suffix) {
    snprintf(topic, sizeof(topic), "%s/light/%u/%s", base, channel, suffix);
}
bool sameState(const LightState& a, const LightState& b) {
    return a.available == b.available && a.on == b.on && a.r == b.r && a.g == b.g && a.b == b.b &&
           a.brightness == b.brightness && a.owner==b.owner && a.mode==b.mode && a.reverse==b.reverse && a.boot==b.boot &&
           a.count==b.count && a.fan.ring==b.fan.ring && a.fan.hub==b.fan.hub &&
           a.reactiveFresh==b.reactiveFresh && a.audioFresh==b.audioFresh &&
           !memcmp(&a.scene,&b.scene,sizeof(a.scene)) && !memcmp(&a.reactive,&b.reactive,sizeof(a.reactive)) &&
           !memcmp(&a.audio,&b.audio,sizeof(a.audio)) && !memcmp(&a.geometry,&b.geometry,sizeof(a.geometry));
}
}

void LightMqtt::poll(ArgbController& leds, bool discovery, uint32_t now) {
    if (!connected()) return;
    const auto session = session_.load();
    LightCommand command;
    for (unsigned n = 0; n < 8 && commands_.pop(command); ++n) {
        if (!connected() || !freshCommand(command, session_.load(), millis())) continue;
        if (powerCommand(command)) lightpins::requestPcPower(pcAction(command));
        else if(!lightota::busy()&&!lightpins::restartPending()) applyCommand(leds, command);
    }
    if (session == snapshotSession_ && now - snapshotAt_ < 200U) return;
    Snapshot snapshot;
    snapshot.generation = desired_.generation;
    snapshot.session = session;
    snapshot.when = now;
    snapshot.discovery = discovery;
    snapshot.pc = lightpins::pcPowerStatus();
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        snapshot.zones[ch] = readLight(leds, ch);snapshot.groups[ch]=readGroup(leds,ch+1);
    }
    snapshot.policy=leds.pcPolicy();snapshot.presence=leds.pcPresenceState(now);snapshot.host=leds.pcHostState();
    snapshot.budget=leds.powerBudget();snapshot.master=leds.lightingEnabled();snapshot.standby=leds.pcStandby();
    snapshot.output=leds.lightingOutputEnabled();memcpy(snapshot.dimensions,leds.spatialDimensions(),sizeof(snapshot.dimensions));
    if (snapshots_.push(snapshot)) { snapshotAt_ = now; snapshotSession_ = session; }
}
void LightMqtt::run(void* arg) {
    auto& self = *static_cast<LightMqtt*>(arg);
    for (;;) { self.step(); vTaskDelay(pdMS_TO_TICKS(20)); }
}
void LightMqtt::shutdown() {
    const auto oldSession = session_.exchange(0);
    activeGeneration_.store(0);
    sent_ = false;
    if (!client_) return;
    if (oldSession) {
        char topic[70];
        snprintf(topic, sizeof(topic), "%s/availability", running_.base);
        publish(topic, "offline"); // graceful disable; unplanned loss uses LWT
    }
    esp_mqtt_client_stop(client_);
    esp_mqtt_client_destroy(client_);
    // Stop has joined the ESP-MQTT task; its callbacks can no longer update session.
    session_.store(0);
    activeGeneration_.store(0);
    client_ = nullptr;
}
void LightMqtt::step() {
    Config next;
    if (configs_.pop(next)) {
        for (unsigned i = 0; i < 2; ++i) { Config newer; if (configs_.pop(newer)) next = newer; }
        shutdown();
        running_ = next;
        retry_ = false;
    }
    if (!running_.enabled || generation_.load() != running_.generation) {
        if (client_) shutdown();
        return;
    }
    if (!client_) {
        const uint32_t now = millis();
        if (retry_ && now - attemptedAt_ < 10000U) return;
        attemptedAt_ = now;
        retry_ = true;
        esp_mqtt_client_config_t cfg{};
        cfg.broker.address.hostname = running_.host;
        cfg.broker.address.port = running_.port;
        cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
        cfg.credentials.client_id = running_.base;
        if (running_.user[0]) {
            cfg.credentials.username = running_.user;
            cfg.credentials.authentication.password = running_.password;
        }
        char will[70];
        snprintf(will, sizeof(will), "%s/availability", running_.base);
        cfg.session.last_will.topic = will;
        cfg.session.last_will.msg = "offline";
        cfg.session.last_will.retain = 1;
        cfg.session.protocol_ver = MQTT_PROTOCOL_V_3_1_1;
        cfg.session.keepalive = 15;
        cfg.network.timeout_ms = 1000;
        cfg.network.reconnect_timeout_ms = 10000;
        cfg.buffer.size = 2048;
        client_ = esp_mqtt_client_init(&cfg);
        if (client_ && (esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, event, this) != ESP_OK ||
                        esp_mqtt_client_start(client_) != ESP_OK)) shutdown();
        return;
    }
    if (!snapshots_.pop(working_)) return;
    snapshots_.pop(working_);
    const auto& snap=working_;
    if (!current(snap)) return;
    if (publishState(snap)) { last_ = snap; sent_ = true; }
    else sent_ = false; // Repair partial writes even if the next state matches last_.
}
void LightMqtt::event(void* arg, esp_event_base_t, int32_t id, void* raw) {
    auto& self = *static_cast<LightMqtt*>(arg);
    auto* event = static_cast<esp_mqtt_event_handle_t>(raw);
    if (id == MQTT_EVENT_DISCONNECTED) { self.session_.store(0); self.activeGeneration_.store(0); return; }
    const auto& cfg = self.running_;
    if (cfg.generation != self.generation_.load()) return;
    if (id == MQTT_EVENT_CONNECTED) {
        char topic[90];
        bool ok = true;
        for (const char* suffix : {"light/+/set","light/+/+/set","group/+/set","group/+/+/set","settings/+/set","pc/set","pc/force_off/set"}) {
            snprintf(topic,sizeof(topic),"%s/%s",cfg.base,suffix);
            if(esp_mqtt_client_subscribe(event->client,topic,0)<0)ok=false;
        }
        if (ok) {
            self.session_.store(self.serial_.fetch_add(1) + 1);
            self.activeGeneration_.store(cfg.generation);
        } else {
            esp_mqtt_client_reconnect(event->client);
        }
    } else if (id == MQTT_EVENT_DATA) {
        LightCommand command;
        command.session = self.session_.load();
        command.when = millis();
        if (command.session && decodeCommand(cfg.base, event->topic, event->topic_len,
                event->data, event->data_len, event->total_data_len, event->current_data_offset,
                event->retain, event->dup, event->qos, command)) self.commands_.push(command);
    }
}
bool LightMqtt::publish(const char* topic, const char* text) const {
    return esp_mqtt_client_publish(client_, topic, text, 0, 0, true) >= 0;
}
bool LightMqtt::current(const Snapshot& snapshot) const {
    return snapshot.session && snapshot.session == session_.load() && snapshot.generation == generation_.load() &&
           millis() - snapshot.when <= 1000U;
}
bool LightMqtt::publish(const Snapshot& snapshot, const char* topic, const char* text) const {
    // The preceding publish may have blocked through a reconnect or long stall.
    return current(snapshot) && publish(topic, text);
}
bool LightMqtt::publishDiscovery(const Snapshot& snapshot, uint8_t ch, bool enabled) const {
    char topic[100], config[1536];
    return discoveryRecord(running_.base, ch + 1, enabled, topic, sizeof(topic), config, sizeof(config)) &&
           publish(snapshot, topic, config);
}

bool LightMqtt::publishPower(const Snapshot& snapshot, bool first) const {
    const auto& now = snapshot.pc;
    const auto& before = last_.pc;
    char topic[110], config[768];
    // Clear retained availability first on a new session. State is always
    // published before re-enabling commands, including unknown (HA: "None").
    if (first || now.available != before.available || now.forceAvailable != before.forceAvailable) {
        for (const char* suffix : {"availability", "force_off/availability"}) {
            snprintf(topic, sizeof(topic), "%s/pc/%s", running_.base, suffix);
            if (!publish(snapshot, topic, "offline")) return false;
        }
    }
    if (first || snapshot.discovery != last_.discovery || now.configured != before.configured) {
        for (bool force : {false, true}) {
            if (!powerDiscoveryRecord(running_.base, force, snapshot.discovery && now.configured,
                                      topic, sizeof(topic), config, sizeof(config)) || !publish(snapshot, topic, config)) return false;
        }
    }
    if (first || now.state != before.state) {
        snprintf(topic, sizeof(topic), "%s/pc/state", running_.base);
        const char* value = now.state == lightpower::State::On ? "ON" : now.state == lightpower::State::Off ? "OFF" : "None";
        if (!publish(snapshot, topic, value)) return false;
    }
    if (first || now.available != before.available || now.forceAvailable != before.forceAvailable) {
        snprintf(topic, sizeof(topic), "%s/pc/availability", running_.base);
        if (!publish(snapshot, topic, now.available ? "online" : "offline")) return false;
        snprintf(topic, sizeof(topic), "%s/pc/force_off/availability", running_.base);
        if (!publish(snapshot, topic, now.forceAvailable ? "online" : "offline")) return false;
    }
    return true;
}


bool LightMqtt::publishRich(const Snapshot& snapshot,bool first) const {
    char topic[110],data[1536];
    const auto send=[&](const char* family,unsigned zone,const char* suffix,const char* text) {
        if(zone)snprintf(topic,sizeof(topic),"%s/%s/%u/%s",running_.base,family,zone,suffix);
        else snprintf(topic,sizeof(topic),"%s/settings/%s",running_.base,suffix);
        return publish(snapshot,topic,text);
    };
    const auto number=[&](const char* family,unsigned zone,const char* suffix,unsigned value) {
        char text[24];snprintf(text,sizeof(text),"%u",value);return send(family,zone,suffix,text);
    };
    const auto color=[&](const char* family,unsigned zone,const char* suffix,const uint8_t* rgb) {
        char text[20];snprintf(text,sizeof(text),"%u,%u,%u",rgb[0],rgb[1],rgb[2]);return send(family,zone,suffix,text);
    };
    const auto settings=[&](const char* family,unsigned zone,const Setting* fields,size_t count,bool enabled) {
        for(size_t i=0;i<count;++i)
            if(!settingDiscovery(running_.base,family,zone,fields[i],enabled,topic,sizeof(topic),data,sizeof(data))||
               !publish(snapshot,topic,data))return false;
        return true;
    };
    const auto sceneJson=[](const argbeffects::Scene& scene,char* out,size_t cap) {
        const int n=snprintf(out,cap,
            "{\"pattern\":%u,\"primary\":[%u,%u,%u],\"secondary\":[%u,%u,%u],\"speed\":%u,\"brightness\":%u,\"direction\":%u}",
            scene.pattern,scene.primary[0],scene.primary[1],scene.primary[2],scene.secondary[0],scene.secondary[1],
            scene.secondary[2],scene.speed,scene.brightness,scene.direction);
        return n>0&&size_t(n)<cap;
    };
    for(uint8_t ch=0;ch<board::kChannelCount;++ch) {
        const auto& now=snapshot.zones[ch];const auto& before=last_.zones[ch];const unsigned zone=ch+1;
        if((first||snapshot.discovery!=last_.discovery||now.available!=before.available)&&
           !settings("light",zone,zoneSettings,sizeof(zoneSettings)/sizeof(*zoneSettings),snapshot.discovery&&now.available))return false;
        if(!now.available||(!first&&sameState(now,before)))continue;
        if(!send("light",zone,"effect/state",effectName(now))||
           !number("light",zone,"speed/state",now.scene.speed)||
           !send("light",zone,"direction/state",now.scene.direction?"ON":"OFF")||
           !send("light",zone,"boot/state",now.boot?"ON":"OFF")||
           !number("light",zone,"count/state",now.count)||
           !send("light",zone,"reverse/state",now.reverse?"ON":"OFF")||
           !number("light",zone,"ring_leds/state",now.fan.ring)||
           !color("light",zone,"primary/state",now.scene.primary)||
           !color("light",zone,"secondary/state",now.scene.secondary))return false;
        const auto& r=now.reactive;const auto& a=now.audio;const auto& g=now.geometry;
        char fx[160],reactiveFx[160];
        if(!sceneJson(now.scene,fx,sizeof(fx))||!sceneJson(r.scene,reactiveFx,sizeof(reactiveFx)))return false;
        const int n=snprintf(data,sizeof(data),
            "{\"mode\":%u,\"group_owner\":%u,\"count\":%u,\"reverse\":%u,\"ring_leds\":%u,\"hub_leds\":%u,\"boot\":%u,\"effect\":%s,"
            "\"reactive\":{\"source\":%u,\"fallback\":%u,\"style\":%u,\"low\":%lu,\"high\":%lu,\"fresh\":%u,\"scene\":%s},"
            "\"audio\":{\"style\":%u,\"gain\":%u,\"brightness\":%u,\"fresh\":%u,\"primary\":[%u,%u,%u],\"secondary\":[%u,%u,%u]},"
            "\"xyz\":{\"kind\":%u,\"center\":[%u,%u,%u],\"u\":[%d,%d,%d],\"v\":[%d,%d,%d],\"size\":%u}}",
            unsigned(now.mode),now.owner,now.count,now.reverse,now.fan.ring,now.fan.hub,now.boot,fx,
            r.source,r.fallback,r.style,static_cast<unsigned long>(r.low),static_cast<unsigned long>(r.high),now.reactiveFresh,reactiveFx,
            a.style,a.gain,a.brightness,now.audioFresh,a.primary[0],a.primary[1],a.primary[2],a.secondary[0],a.secondary[1],a.secondary[2],
            g.kind,g.center[0],g.center[1],g.center[2],g.u[0],g.u[1],g.u[2],g.v[0],g.v[1],g.v[2],g.size);
        if(n<=0||size_t(n)>=sizeof(data)||!send("light",zone,"attributes",data))return false;
    }
    for(uint8_t index=0;index<board::kChannelCount;++index) {
        const auto& now=snapshot.groups[index];const auto& before=last_.groups[index];const unsigned slot=index+1;
        if(first||snapshot.discovery!=last_.discovery||now.available!=before.available) {
            if(!discoveryRecord(running_.base,slot,snapshot.discovery&&now.available,topic,sizeof(topic),data,sizeof(data),true)||
               !publish(snapshot,topic,data)||
               !settings("group",slot,groupSettings,sizeof(groupSettings)/sizeof(*groupSettings),snapshot.discovery&&now.available))return false;
        }
        if(!now.available||(!first&&now.on==before.on&&now.boot==before.boot&&now.activeMask==before.activeMask&&
                           !memcmp(&now.group,&before.group,sizeof(now.group))))continue;
        const auto& g=now.group;
        if(!send("group",slot,"state",now.on?"ON":"OFF")||
           !send("group",slot,"effect/state",now.activeMask?argbeffects::patternName(g.scene.pattern):"OFF")||
           !number("group",slot,"brightness/state",g.scene.brightness)||
           !number("group",slot,"speed/state",g.scene.speed)||
           !send("group",slot,"direction/state",g.scene.direction?"ON":"OFF")||
           !send("group",slot,"boot/state",now.boot?"ON":"OFF")||
           !number("group",slot,"layout/state",g.layout)||
           !color("group",slot,"rgb/state",g.scene.primary)||
           !color("group",slot,"primary/state",g.scene.primary)||
           !color("group",slot,"secondary/state",g.scene.secondary))return false;
        char fx[160];if(!sceneJson(g.scene,fx,sizeof(fx)))return false;
        int n=snprintf(data,sizeof(data),
            "{\"count\":%u,\"active_mask\":%u,\"layout\":%u,\"gap\":%u,\"reverse_mask\":%u,\"boot\":%u,\"effect\":%s,\"channels\":[",
            g.count,now.activeMask,g.layout,g.gap,g.reverseMask,now.boot,fx);
        if(n<=0||size_t(n)>=sizeof(data))return false;
        size_t at=n;
        const auto append=[&](const char* format,unsigned a,unsigned b) {
            const int used=snprintf(data+at,sizeof(data)-at,format,a,b);
            if(used<0||size_t(used)>=sizeof(data)-at)return false;
            at+=used;return true;
        };
        for(uint8_t i=0;i<g.count;++i)if(!append(i?",%u":"%u",g.channels[i],0))return false;
        if(!append("],\"rotation\":[",0,0))return false;
        for(uint8_t i=0;i<8;++i)if(!append(i?",%u":"%u",g.rotation[i],0))return false;
        if(!append("],\"xy\":[",0,0))return false;
        for(uint8_t i=0;i<8;++i)if(!append(i?",[%u,%u]":"[%u,%u]",g.xy[i][0],g.xy[i][1]))return false;
        if(!append("]}",0,0)||!send("group",slot,"attributes",data))return false;
    }
    if((first||snapshot.discovery!=last_.discovery)&&
       !settings("settings",0,globalSettings,sizeof(globalSettings)/sizeof(*globalSettings),snapshot.discovery))return false;
    const auto& p=snapshot.policy;const auto& q=last_.policy;
    const bool changed=first||p.enabled!=q.enabled||p.timeoutMs!=q.timeoutMs||p.waitAtBoot!=q.waitAtBoot||
        p.hostEvents!=q.hostEvents||p.restoreStream!=q.restoreStream||snapshot.master!=last_.master||
        snapshot.standby!=last_.standby||snapshot.output!=last_.output||snapshot.budget!=last_.budget||
        snapshot.presence!=last_.presence||snapshot.host!=last_.host||
        memcmp(snapshot.dimensions,last_.dimensions,sizeof(snapshot.dimensions));
    if(!changed)return true;
    if(!send("",0,"master/state",snapshot.master?"ON":"OFF")||!number("",0,"budget/state",snapshot.budget)||
       !send("",0,"presence/state",p.enabled?"ON":"OFF")||!number("",0,"timeout/state",p.timeoutMs/1000)||
       !send("",0,"wait_at_boot/state",p.waitAtBoot?"ON":"OFF")||!send("",0,"host_events/state",p.hostEvents?"ON":"OFF")||
       !send("",0,"restore_stream/state",p.restoreStream?"ON":"OFF"))return false;
    const int n=snprintf(data,sizeof(data),
        "{\"master\":%u,\"standby\":%u,\"output_enabled\":%u,\"budget_ma\":%u,\"presence\":\"%s\",\"host\":\"%s\","
        "\"timeout_ms\":%lu,\"wait_at_boot\":%u,\"host_events\":%u,\"restore_stream\":%u,\"box\":[%u,%u,%u]}",
        snapshot.master,snapshot.standby,snapshot.output,snapshot.budget,lightpresence::stateName(snapshot.presence),
        lightpresence::hostName(snapshot.host),static_cast<unsigned long>(p.timeoutMs),p.waitAtBoot,p.hostEvents,p.restoreStream,
        snapshot.dimensions[0],snapshot.dimensions[1],snapshot.dimensions[2]);
    return n>0&&size_t(n)<sizeof(data)&&send("",0,"attributes",data);
}

bool LightMqtt::publishState(const Snapshot& snapshot) {
    const bool first = !sent_ || last_.session != snapshot.session;
    char topic[90], value[16];
    if (!publishPower(snapshot, first)) return false;
    for (uint8_t ch = 0; ch < board::kChannelCount; ++ch) {
        if (!current(snapshot)) return false;
        const auto& now = snapshot.zones[ch];
        const auto& before = last_.zones[ch];
        // A zone removed by a saved pin map may still have a retained HA
        // entity from the previous boot. Publish a tombstone for it too.
        if ((first || snapshot.discovery != last_.discovery || now.available != before.available) &&
            !publishDiscovery(snapshot, ch, snapshot.discovery && now.available)) return false;
        if (!now.available || (!first && sameState(now, before))) continue;
        zoneTopic(topic, running_.base, ch + 1, "state");
        if (!publish(snapshot, topic, now.on ? "ON" : "OFF")) return false;
        zoneTopic(topic, running_.base, ch + 1, "rgb/state");
        snprintf(value, sizeof(value), "%u,%u,%u", now.r, now.g, now.b);
        if (!publish(snapshot, topic, value)) return false;
        zoneTopic(topic, running_.base, ch + 1, "brightness/state");
        snprintf(value, sizeof(value), "%u", now.brightness);
        if (!publish(snapshot, topic, value)) return false;
    }
    if(!publishRich(snapshot,first))return false;
    if (first) {
        snprintf(topic, sizeof(topic), "%s/availability", running_.base);
        if (!publish(snapshot, topic, "online")) return false;
    }
    return true;
}
}

#include <cassert>
#include <iostream>

#include "Arduino.h"
#include "BoardConfig.h"
#include "FirmwareBuild.h"
#include "WebRequest.h"
#include "FanController.h"
#include "ArgbController.h"
#include "SerialConsole.h"
#include "CoolingController.h"

int main() {
    FanController fans;
    ArgbController leds;
    assert(fans.begin());
    assert(leds.begin());
    for (unsigned ch = 0; ch < 8; ++ch) {
        assert(mock::duty[ch] == 255); // active-high 12V power enable
        assert(fans.getPercent(ch) == 100);
    }

    assert(fans.setPercent(1, 0));
    assert(mock::duty[1] == 0);
    assert(fans.setPercent(0, 50));
    assert(mock::duty[0] == 128);
    assert(!fans.setPercent(8, 50));
    assert(!fans.setPercent(0, 101));

    mock::pulse(board::kFanTachPins[0], 40);
    mock::currentMs = 1000;
    fans.update(mock::currentMs);
    assert(fans.getRpm(0) == 1200);
    assert(fans.getRpm(1) == 0);
    mock::currentMs = 2000;
    fans.update(mock::currentMs);
    assert(fans.getRpm(0) == 0);

    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    SerialConsole console(Serial, fans, leds, cooling);
    console.begin();
    Serial.out.clear();
    Serial.send("FANFLOOR 1 35 20\nCONFIG 1\nFANFLOOR 1 20 35\nFANFLOOR 1 AUTO AUTO\n");
    console.poll();
    assert(Serial.out.find("OK FANFLOOR_SAVED")!=std::string::npos);
    assert(Serial.out.find("PWMSTART=35 PWMRUN=20 EFFECTIVE_START=35 EFFECTIVE_RUN=20")!=std::string::npos);
    assert(Serial.out.find("ERR arguments")!=std::string::npos);
    assert(!cooling.pwmFloorSettings(0).manual());
    Serial.out.clear();
    Serial.send("LEDCAL 3 1\nLEDCAL 3 0\nLEDCAL 3 2\n");console.poll();
    assert(Serial.out.find("OK LEDCAL CH=3 ON=1")!=std::string::npos);
    assert(Serial.out.find("OK LEDCAL CH=3 ON=0")!=std::string::npos);
    assert(Serial.out.find("ERR arguments")!=std::string::npos);
    Serial.out.clear();
    Serial.send("FAN 1 45\nLED 3 255 0 0\nBRIGHT 3 80\nRAINBOW 2\nSTATUS\n");
    console.poll();
    assert(fans.getPercent(0) == 100); // no fresh PC temperature: fail-safe stays active
    assert(leds.getMode(2) == ArgbController::Mode::Solid);
    assert(leds.getBrightness(2) == 80);
    assert(leds.getMode(1) == ArgbController::Mode::Rainbow);
    assert(Serial.out.find("CH 1 FAN=100% RPM=0") != std::string::npos);

    Serial.out.clear();
    Serial.send("FAN 9 80\nFAN 1 101\nALLFAN 70\nALLOFF\n");
    console.poll();
    assert(Serial.out.find("ERR arguments") != std::string::npos);
    for (unsigned ch = 0; ch < 8; ++ch) {
        assert(fans.getPercent(ch) == 100);
        assert(leds.getMode(ch) == ArgbController::Mode::Off);
    }
    Serial.out.clear();
    Serial.send(std::string(300, 'A') + "\nFAN 2 60\n");
    console.poll();
    assert(Serial.out.find("ERR line too long") != std::string::npos);
    assert(fans.getPercent(1) == 100);

    // USB binary pixel stream (sACN bridge) must coexist with text fan control.
    // Fixed Python reference: encode_rgb_frame(3, bytes.fromhex("ff000000ff00"))
    // == a55a030200ff000000ff00d0ed (CRC16-CCITT-FALSE).
    leds.setOff(2);
    const uint8_t pixelBytes[] = {0xA5, 0x5A, 0x03, 0x02, 0x00,
                                  0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00,
                                  0xD0, 0xED};
    std::string pixelPacket(reinterpret_cast<const char*>(pixelBytes), sizeof(pixelBytes));
    Serial.send(pixelPacket.substr(0, 7));
    console.poll();
    assert(leds.getMode(2) == ArgbController::Mode::Off);
    Serial.send(pixelPacket.substr(7) + "LEDS\nFAN 3 65\n");
    console.poll();
    assert(leds.getMode(2) == ArgbController::Mode::External);
    assert(leds.getBrightness(2) == 255);
    assert(fans.getPercent(2) == 100);
    assert(Serial.out.find("LEDCOUNTS 30 30 30 30 30 30 30 30") != std::string::npos);

    // Shutdown policy is opt-in, and distinguishes hardware OFF from mere silence.
    {
        PcStandbyPolicy p;assert(p.begin(0));
        assert(p.config().mode==PcStandbyPolicy::Disabled);
        PcStandbyPolicy::Config cfg;cfg.mode=PcStandbyPolicy::Both;cfg.timeout=15;cfg.cooldown=30;
        assert(p.configure(cfg,0));
        p.update(15000,false);assert(!p.off());
        p.update(15001,true);assert(p.argbPaused()&&!p.fansPaused());
        p.update(45001,true);assert(p.fansPaused()&&p.trustedOff());
        p.noteActivity(45002);p.update(45002,true);assert(!p.off());
        p.update(60002,true);assert(p.off());
        p.update(60003,false);assert(!p.off());
        cfg.mode=PcStandbyPolicy::Port;assert(p.configure(cfg,70000));
        p.update(85000,false);p.update(115000,false);
        assert(p.fansPaused()&&!p.trustedOff());
        PcStandbyPolicy restored;assert(restored.begin(120000));
        assert(restored.config().mode==PcStandbyPolicy::Port);
        cfg.mode=0;assert(restored.configure(cfg,120000));
        cfg.mode=PcStandbyPolicy::Port;
        Preferences::failNextWrite();
        assert(!restored.configure(cfg,120000));
        assert(restored.config().mode==0);
        const uint32_t wrapStart=0xfffff000U;
        assert(restored.configure(cfg,wrapStart));
        restored.update(wrapStart+14999U,false);assert(!restored.off());
        restored.update(wrapStart+15000U,false);assert(restored.off()&&!restored.fansPaused());
        restored.update(wrapStart+45000U,false);assert(restored.fansPaused());
        restored.noteActivity(wrapStart+45001U);restored.update(wrapStart+45001U,false);
        assert(!restored.off());
        cfg.mode=0;assert(restored.configure(cfg,120000));
        // Separate ARGB pause must never overwrite the HA master.
        leds.setLightingEnabled(false);leds.setPcStandby(true);leds.setPcStandby(false);
        assert(!leds.lightingOutputEnabled());leds.setLightingEnabled(true);
    }

    // Malformed CRC and partial frame timeout must be discarded without modifying pixels.
    leds.setOff(3);
    std::string badCrc = pixelPacket;
    badCrc[2] = 4;  // channel changed but checksum stays from channel 3
    Serial.send(badCrc);
    console.poll();
    assert(leds.getMode(3) == ArgbController::Mode::Off);
    Serial.send(pixelPacket.substr(0, 5));
    console.poll();
    mock::currentMs += 500;
    console.poll();  // discard truncated packet
    Serial.send("FAN 4 77\n");
    console.poll();
    assert(fans.getPercent(3) == 100);

    // Invalid RGB header: any following bytes must not execute fan commands.
    const uint8_t invalidLength[] = {0xA5, 0x5A, 0x02, 0xFF, 0x7F};
    Serial.send(std::string(reinterpret_cast<const char*>(invalidLength), 5) + "FAN 4 0\n");
    console.poll();
    assert(fans.getPercent(3) == 100); // rejected binary header cannot change output
    mock::currentMs += 500;
    console.poll();
    Serial.send("FAN 4 45\n");
    console.poll();
    assert(fans.getPercent(3) == 100);

    leds.setRainbow(0);
    mock::currentMs = 2040;
    leds.update(mock::currentMs);
    // Default curves start at 25% and reach full fan PWM at 80 C.
    assert(CoolingController::interpolate(cooling.curve(0), 250) == 25);
    assert(CoolingController::interpolate(cooling.curve(0), 800) == 100);
    assert(CoolingController::interpolate(cooling.curve(0), 425) == 45);
    CoolingController::CurvePoint bad[5] = {{25, 20}, {30, 40}, {20, 50}, {70, 80}, {80, 100}};
    assert(!cooling.setCurve(0, bad));
    CoolingController::CurvePoint custom[5] = {{20, 30}, {30, 40}, {45, 60}, {60, 80}, {75, 100}};
    assert(cooling.setCurve(0, custom));
    assert(cooling.curve(0)[0].pwm == 30);

    // Automatic control follows temperature, but falls back to 100% on link loss.
    assert(cooling.setAuto(0));
    assert(cooling.setStallThreshold(0, 0)); // no simulated tach for channel 1
    cooling.setTemperature(0, 450, mock::currentMs);
    for (int i = 0; i < 65; ++i) { mock::currentMs += 250; if (i % 8 == 0) cooling.setTemperature(0, 450, mock::currentMs); cooling.update(mock::currentMs); }
    assert(fans.getPercent(0) == 60);
    mock::currentMs += CoolingController::kSensorTimeoutMs + 500;
    cooling.update(mock::currentMs);
    assert(fans.getPercent(0) == 100);

    // Serial command persists a new five-point temperature curve.
    Serial.out.clear();
    Serial.send("CURVE 1 20 30 30 40 45 60 60 80 75 100\nCURVE? 1\nTEMP 1 425\nAUTO 1\nPING\n");
    console.poll();
    assert(Serial.out.find("OK CURVE_SAVED") != std::string::npos);
    assert(Serial.out.find("CURVE 1 20 30 30 40 45 60 60 80 75 100") != std::string::npos);
    assert(Serial.out.find("PONG 5") != std::string::npos);

    // Transactional volatile profiles must never overwrite saved NVS curves.
    Serial.out.clear();
    Serial.send("RTCURVE BEGIN\n");
    for (unsigned ch = 1; ch <= 8; ++ch)
        Serial.send("RTCURVE SET " + std::to_string(ch) +
                    " 25 75 35 80 50 85 65 95 80 100\n");
    Serial.send("RTCURVE COMMIT\nRTCURVE?\n");
    console.poll();
    assert(Serial.out.find("RTCURVE ACTIVE=1") != std::string::npos);
    assert(cooling.runtimeProfileActive(mock::currentMs));
    assert(cooling.curve(0)[0].pwm == 30); // Persistent curve unchanged.
    mock::currentMs += 20001U;
    cooling.update(mock::currentMs);
    assert(!cooling.runtimeProfileActive(mock::currentMs));
    Serial.out.clear();
    Serial.send("RTCURVE?\n");
    console.poll();
    assert(Serial.out.find("RTCURVE ACTIVE=0") != std::string::npos);

    // A calibration sweep logs 21 PWM/RPM samples, then saves them to NVS.
    Serial.out.clear();
    cooling.setTemperature(2, 450, mock::currentMs);
    mock::pulse(board::kFanTachPins[2], 40);
    mock::currentMs += 1000;
    fans.update(mock::currentMs);
    mock::pulse(board::kFanTachPins[2], 40);
    mock::currentMs += 1000;
    fans.update(mock::currentMs);
    cooling.setTemperature(2, 450, mock::currentMs);
    assert(cooling.startCalibration(2, mock::currentMs));
    assert(!cooling.startCalibration(1, mock::currentMs));
    for (int step = 0; step < 21; ++step) {
        mock::currentMs += (step == 0 ? 1200 : 0);
        cooling.update(mock::currentMs);
        // Synthesize TACH pulses every 500 ms for a fan with RPM growing with PWM.
        for (int quarter = 0; quarter < 8; ++quarter) {
            const uint8_t duty = fans.getPercent(2);
            if (duty >= 25) mock::pulse(board::kFanTachPins[2], duty / 5 + 3);
            mock::currentMs += 500;
            cooling.setTemperature(2, 450, mock::currentMs);
            fans.update(mock::currentMs);
            cooling.update(mock::currentMs);
        }
    }
    assert(!cooling.calibrationActive());
    assert(cooling.hasCalibration(2));
    assert(cooling.rpmAt(2, 20) > 0);
    assert(cooling.minStartPwm(2) == 25);
    assert(cooling.minRunPwm(2) == 25);
    assert(Serial.out.find("CAL_POINT 3 100 ") != std::string::npos);
    assert(Serial.out.find("CAL_SAVED 3") != std::string::npos);

    // Simulate reboot: NVS state must survive object reconstruction.
    CoolingController afterReboot(fans, Serial);
    assert(afterReboot.begin());
    assert(afterReboot.hasCalibration(2));
    assert(afterReboot.rpmAt(2, 20) == cooling.rpmAt(2, 20));
    assert(afterReboot.curve(0)[0].pwm == 30);

    // PPR changes invalidate stored RPM calibration (including across reboot).
    // The physical fan PWM thresholds remain unchanged.
    const uint8_t startPwm = afterReboot.minStartPwm(2);
    assert(afterReboot.setPulsesPerRevolution(2, 4));
    assert(afterReboot.pulsesPerRevolution(2) == 4);
    assert(!afterReboot.hasCalibration(2));
    assert(!afterReboot.closedLoop(2));
    assert(afterReboot.rpmAt(2, 20) == 0);
    assert(afterReboot.minStartPwm(2) == startPwm);
    CoolingController afterPprReboot(fans, Serial);
    assert(afterPprReboot.begin());
    assert(afterPprReboot.pulsesPerRevolution(2) == 4);
    assert(!afterPprReboot.hasCalibration(2));

    afterReboot.setTemperature(3, 450, mock::currentMs);
    mock::pulse(board::kFanTachPins[3], 40);
    mock::currentMs += 1000;
    fans.update(mock::currentMs);
    mock::pulse(board::kFanTachPins[3], 40);
    mock::currentMs += 1000;
    fans.update(mock::currentMs);
    afterReboot.setTemperature(3, 450, mock::currentMs);
    assert(afterReboot.startCalibration(3, mock::currentMs));
    assert(afterReboot.cancelCalibration());
    assert(!afterReboot.hasCalibration(3));

    // 3-pin is the first-boot default: two native GPIO per channel.
    FanController multi;
    assert(multi.begin());
    assert(multi.configuredType(0) == FanController::Type::ThreePin);
    assert(multi.dcHardwareAvailable()); // host simulation was compiled with PWM validated
    assert(multi.setPercent(0, 35));
    assert(multi.getPercent(0) == 35);
    assert(multi.setType(1, FanController::Type::TwoPin));
    assert(multi.setPercent(1, 40));
    assert(!multi.hasRpmFeedback(1));
    assert(multi.getRpm(1) == 0);
    assert(multi.setType(1, FanController::Type::ThreePin));
    assert(multi.hasRpmFeedback(1));
    assert(!multi.setType(2, static_cast<FanController::Type>(4)));
    assert(multi.configuredType(2) == FanController::Type::ThreePin);
    // No presence-sense line, so a physical fan type is never detected.
    assert(multi.detectedType(0) == FanController::Type::Unknown);
    assert(multi.detectedType(2) == FanController::Type::Unknown);
    assert(!multi.setType(0, static_cast<FanController::Type>(0)));
    Serial.out.clear();
    Serial.send("TYPE? 1\nTYPE 1 AUTO\nTYPE 1 3\nSTATUS\n");
    console.poll();
    assert(Serial.out.find("TYPE 1 SET=3 DETECTED=255 RPM_OK=1 DC_HW=1") != std::string::npos);
    assert(Serial.out.find("ERR TYPE must be 2 or 3") != std::string::npos);
    assert(Serial.out.find("OK TYPE_SAVED") != std::string::npos);
    assert(Serial.out.find("TYPE=3 RPM_OK=1") != std::string::npos);

    Serial.out.clear();
    Serial.send("VERSION?\n");
    console.poll();
    assert(Serial.out.find("FXLAYOUT=24")!=std::string::npos);
    assert(Serial.out.find("FXMAX=30")!=std::string::npos);
    assert(Serial.out.find("RESONANCE=1")!=std::string::npos);
    assert(Serial.out.find("HA_GROUP=1")!=std::string::npos);
    assert(Serial.out.find(" RELEASE=" FANARGB_RELEASE_VERSION " BUILD=" FANARGB_BUILD_COMMIT)!=std::string::npos);
    Serial.out.clear();
    Serial.send("RESON 1 900 1100 0 0\nRESON? 1\n");
    console.poll();
    assert(Serial.out.find("OK RESON")!=std::string::npos);
    assert(Serial.out.find("RESON CH=1 LOW1=900 HIGH1=1100 LOW2=0 HIGH2=0")!=std::string::npos);
    Serial.out.clear();
    const std::string geometry=" 100 200 400 200 100 200 100 200 100 200 100 200 100 200 100 200";
    const std::string spatialSet="FXGROUP SET 1 11 0 0 0 1 0 0 0 255 0 0 3 64 0 2 1 2 0 0 0 0 0 0 0 0";
    Serial.out.clear();
    Serial.send(spatialSet+"\n"); // incomplete geometry must not start anything
    console.poll();
    assert(Serial.out.find("ERR arguments")!=std::string::npos);
    assert(leds.groupActiveMask(1)==0);
    Serial.out.clear();
    Serial.send(spatialSet+geometry+"\nFXGROUP? 1\n");
    console.poll();
    assert(Serial.out.find("OK FXGROUP")!=std::string::npos);
    assert(Serial.out.find("XY=100,200,400,200,100,200")!=std::string::npos);
    assert(leds.groupActiveMask(1)==3);
    assert(leds.group(1).xy[1][0]==400);
    Serial.out.clear();
    Serial.send(spatialSet+" 0 200 400 200 100 200 100 200 100 200 100 200 100 200 100 200\n");
    console.poll();
    assert(Serial.out.find("ERR FXGROUP")!=std::string::npos);
    assert(leds.group(1).xy[0][0]==100); // invalid write leaves old active scene
    Serial.out.clear();
    Serial.send("FXGROUP SET 1 24 0 0 0 30 0 0 0 255 0 0 3 64 0 2 1 2 0 0 0 0 0 0 0 0"+geometry+"\nFXGROUP? 1\n");
    console.poll();
    assert(Serial.out.find("LAYOUT=24")!=std::string::npos);
    assert(Serial.out.find("MODE=30")!=std::string::npos);
    assert(leds.group(1).layout==24 && leds.group(1).scene.pattern==30);
    {
        const char* host="192.168.1.80:8080";
        webcontrol::Action action;
        auto parse=[&](const std::string& s){return webcontrol::parseRequest(s.c_str(),s.size(),host,action);};
        const std::string h=std::string("Host: ")+host+"\r\n";
        const std::string local="X-FanARGB-Local: 1\r\n";
        assert(parse("GET / HTTP/1.1\r\n"+h+"\r\n")==webcontrol::Request::Page);
        assert(parse("GET /api/state HTTP/1.1\r\n"+h+"\r\n")==webcontrol::Request::State);
        assert(parse("GET /api/state HTTP/1.1\r\nHost: attacker.example\r\n\r\n")==webcontrol::Request::Forbidden);
        const std::string body="group/1/effect/set=30";
        const std::string post="POST /api/action HTTP/1.1\r\n"+h+local+"Content-Length: "+std::to_string(body.size())+"\r\n\r\n";
        assert(parse(post+body.substr(0,5))==webcontrol::Request::Pending);
        assert(parse(post+body)==webcontrol::Request::Action);
        assert(!strcmp(action.topic,"group/1/effect/set")&&!strcmp(action.payload,"30"));
        assert(parse("POST /api/action HTTP/1.1\r\n"+h+"Content-Length: "+std::to_string(body.size())+"\r\n\r\n"+body)==webcontrol::Request::Forbidden);
        const std::string meta="META CHUNK 3421780262 0 31323334";
        assert(parse("POST /api/meta HTTP/1.1\r\n"+h+local+"Content-Length: "+std::to_string(meta.size())+"\r\n\r\n"+meta)==webcontrol::Request::Metadata);
        assert(!strcmp(action.metadata,meta.c_str()));
        assert(!webcontrol::allowedTopic("pc/set"));
        assert(webcontrol::allowedTopic("fan/2/rpm/set"));
        assert(webcontrol::allowedTopic("fan/2/duty/set"));
        assert(!webcontrol::allowedTopic("fan/1/temp/set"));
        assert(!webcontrol::allowedTopic("group/9/set"));
        assert(parse(post+body+"x")==webcontrol::Request::Invalid);
        assert(parse("GET /api/state HTTP/1.1\r\n"+h+h+"\r\n")==webcontrol::Request::Invalid);
        assert(parse("GET /api/state HTTP/1.1\r\n"+h+"Transfer-Encoding: chunked\r\n\r\n")==webcontrol::Request::Invalid);
    }
    Serial.out.clear();
    Serial.send("VERSION?\nREADBACK 1\n");
    console.poll();
    assert(Serial.out.find(" READBACK=1 ")!=std::string::npos);
    assert(Serial.out.find("READBACK {\"schema\":1,\"channel\":1,\"uptimeMs\":")!=std::string::npos);
    assert(Serial.out.find("\"group\":{")!=std::string::npos);
    assert(Serial.out.find("\"channel\":2")==std::string::npos);
    assert(Serial.out.find("READBACK_END")!=std::string::npos);
    Serial.out.clear();
    Serial.send("READBACK\n");
    console.poll();
    assert(Serial.out.find("READBACK {\"schema\":1,\"channel\":8,")!=std::string::npos);
    assert(Serial.out.find("READBACK_END")!=std::string::npos);
    std::cout << "PASS: PWM, RPM, ARGB, serial, curves, NVS, calibration, fan types\n";
}

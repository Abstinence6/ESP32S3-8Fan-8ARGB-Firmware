#include <Arduino.h>
#include "FanController.h"
#include "ArgbController.h"
#include "SerialConsole.h"
#include "CoolingController.h"
#include "NetworkRgbBridge.h"
#include "MqttBridge.h"
#include "PcPowerController.h"
#include "HardwareTemperature.h"
#include "PinMapSettings.h"
#include "CoolingAssistSettings.h"
#include "PidGainsSettings.h"
#include "TemperatureArgbSettings.h"
#include "TemperaturePaletteSettings.h"
#include "OfflineProfiles.h"
#include "AirflowAssistant.h"
#include "LanOta.h"
#include "LanControl.h"
#include "WebControl.h"
#include "LanDiscovery.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <esp_task_wdt.h>
#include <esp_err.h>
namespace { bool watchdogArmed = false; }
#endif

#if FANARGB_LAN_OTA
lancontrol::ControlStream controlStream(Serial);
#else
auto& controlStream=Serial;
#endif
FanController fans;
ArgbController leds;
CoolingAssistSettings coolingAssist;
PidGainsSettings pidGainsSettings;
CoolingController cooling(fans, controlStream, &coolingAssist, &pidGainsSettings);
OfflineProfiles offlineProfiles(cooling, leds);
AirflowAssistant airflowAssistant(fans);
NetworkRgbBridge wifiRgb(leds);
PcPowerController pcPower;
#if FANARGB_LOCAL_SENSORS_ENABLED
HardwareTemperature hardwareTemp;
HardwareTemperature* const localSensors = &hardwareTemp;
#else
HardwareTemperature* const localSensors = nullptr;
#endif
TemperatureArgbSettings temperatureArgbSettings;
TemperaturePaletteSettings temperaturePaletteSettings;
MqttBridge mqtt(cooling, fans, leds, wifiRgb, &pcPower, &offlineProfiles, &airflowAssistant);
SerialConsole console(controlStream, fans, leds, cooling, &wifiRgb, &mqtt, &pcPower, localSensors, &temperatureArgbSettings, &temperaturePaletteSettings, &offlineProfiles, &airflowAssistant);

void setup() {
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
    // Arduino 2.0.17 HWCDC defaults to 256-byte RX/TX queues. The
    // desktop's initial readback alone sends 330 bytes, and responses
    // can exceed 256 bytes while the host is busy. Configure before begin.
    Serial.setRxBufferSize(4096);
    Serial.setTxBufferSize(4096);
#elif !ARDUINO_USB_CDC_ON_BOOT
    // 921600 baud plus blocking NeoPixel::show() needs a large UART RX ring.
    Serial.setRxBufferSize(4096);
#endif
    Serial.begin(board::kSerialBaud);
    // No 'while (!Serial)' here: fan control must start without a PC attached.
    if (!pinmap::settings().begin()) {
        Serial.println(F("FATAL: GPIO map NVS invalid; outputs NOT initialized"));
        Serial.println(F("Recover with PC powered off; hardware fan fail-ON required"));
        while (true) delay(1000);
    }
    if (!fans.begin()) {
        Serial.println(F("FATAL: unable to configure 8 PWM channels"));
        // Leave the fan PWM outputs in their last state; do NOT start RGB.
        // For a guaranteed electrical fail-safe, the external driver must
        // release PWM input HIGH whenever the MCU is off or reset.
        while (true) delay(1000);
    }
    if (!coolingAssist.begin()) Serial.println(F("WARN: cooling assist NVS unavailable"));
    if (!pidGainsSettings.begin()) Serial.println(F("WARN: PID tuning NVS unavailable"));
    if (!cooling.begin()) {
        Serial.println(F("FATAL: NVS initialization failed"));
        while (true) delay(1000);
    }
    if (!leds.begin()) {
        Serial.println(F("FATAL: unable to initialize ARGB strips"));
        while (true) delay(1000);
    }
    if (!offlineProfiles.begin()) Serial.println(F("WARN: offline profile NVS unavailable"));
    if (!airflowAssistant.begin()) Serial.println(F("WARN: airflow NVS unavailable"));
    if (!pcPower.begin(pinmap::settings().applied().pcPower, pinmap::settings().applied().pcSense))
        Serial.println(F("WARN: PC power GPIO unavailable"));
#if FANARGB_LOCAL_SENSORS_ENABLED
    if (!hardwareTemp.begin()) Serial.println(F("WARN: hardware sensor NVS/GPIO unavailable"));
#endif
    wifiRgb.begin();
    if (!mqtt.begin()) Serial.println(F("WARN: MQTT initialization unavailable"));
    if (!temperatureArgbSettings.begin()) Serial.println(F("WARN: temperature ARGB NVS unavailable"));
    if (!temperaturePaletteSettings.begin()) Serial.println(F("WARN: temperature palette NVS unavailable"));
    console.begin();
#if FANARGB_LAN_OTA
    if (!lanota::service().begin()) Serial.println(F("WARN: OTA slot layout or NVS unavailable"));
    if (!lancontrol::transport().begin()) Serial.println(F("WARN: LAN control NVS unavailable"));
    if (!webcontrol::service().begin()) Serial.println(F("WARN: Web control NVS unavailable"));
    if (!landiscovery::service().begin()) Serial.println(F("WARN: LAN discovery task unavailable"));
#endif
#if defined(ARDUINO_ARCH_ESP32)
    // Software recovery from a stalled Arduino loop. Electrical full-speed
    // during MCU reset still requires a physically qualified fail-ON driver.
    const esp_err_t init = esp_task_wdt_init(8, true);
    if (init == ESP_OK || init == ESP_ERR_INVALID_STATE) {
        const esp_err_t add = esp_task_wdt_add(nullptr);
        watchdogArmed = add == ESP_OK || esp_task_wdt_status(nullptr) == ESP_OK;
    }
    if (!watchdogArmed) Serial.println(F("WARN: loop task watchdog not armed"));
#endif
}

void loop() {
#if FANARGB_LAN_OTA
    // OTA is polled in the sole hardware-control task. Once authorized, no
    // Serial/MQTT/profile command can lower fans or change persistent settings.
    pcPower.update(millis());
    if (lanota::service().poll(fans,cooling,pcPower,millis())) {
        mqtt.suspend();
        wifiRgb.suspendDiscovery();
        lancontrol::transport().suspend();
        webcontrol::service().suspend();
        console.resetInput();console.metadata().cancel();
#if defined(ARDUINO_ARCH_ESP32)
        if (watchdogArmed) esp_task_wdt_reset();
#endif
        delay(1);
        return;
    }
    static bool wasLan=false;
    lancontrol::transport().poll(millis());
    const bool lan=lancontrol::transport().active();
    if(lan!=wasLan) {console.resetInput();console.cancelMetadataTransfer();wasLan=lan;}
    if(lan) controlStream.discardUsb();
#endif
    console.poll();
#if FANARGB_LAN_OTA
    if(lan) console.resetInput(); // each validated record is a complete command/frame
#endif
    const uint32_t now = millis();
    fans.update(now);
#if FANARGB_LOCAL_SENSORS_ENABLED
    hardwareTemp.update(now, cooling);
#endif
    cooling.update(now);
    // Cooling protections and fault telemetry remain active. Do not map
    // cooling faults to a blinking ARGB override: lighting is user-controlled.
#if !FANARGB_LAN_OTA
    pcPower.update(now);
#endif
    wifiRgb.update(now);
    mqtt.update(now);
#if FANARGB_LAN_OTA
    webcontrol::service().poll(fans,cooling,leds,mqtt,console.metadata(),millis());
#endif
    // Native visual sensors are sampled AFTER cooling/safety. They must never
    // change PWM, PID or the thermal watchdog. Unavailable readings expire.
    const uint32_t rgbNow = millis();
    static uint32_t lastReactiveSensorsMs = 0;
    // Avoid expensive DS18B20 ROM formatting in the cooling loop on every
    // iteration. Live RGB input changes at most once per 250 ms.
    if (leds.reactiveActive() && rgbNow-lastReactiveSensorsMs >= 250U) {
      lastReactiveSensorsMs = rgbNow;
      for (uint8_t ch=0; ch<board::kChannelCount; ++ch) {
        if (fans.tachReliable(ch))
            leds.setReactiveInput(1U+ch, fans.getRpm(ch)*10U, rgbNow);
        else
            leds.invalidateReactiveInput(1U+ch);
        if (cooling.temperatureFresh(ch, rgbNow))
            leds.setReactiveInput(9U+ch, cooling.temperature(ch), rgbNow);
        else
            leds.invalidateReactiveInput(9U+ch);
#if FANARGB_LOCAL_SENSORS_ENABLED
        char rom[17] = {};
        uint16_t temp = 0;
        uint32_t age = 0;
        bool valid = false;
        if (hardwareTemp.sensorInfo(ch, rom, temp, valid, age, rgbNow) && valid)
            leds.setReactiveInput(17U+ch, temp, rgbNow);
        else
#endif
            leds.invalidateReactiveInput(17U+ch);
        leds.setReactiveInput(33U+ch, cooling.appliedPwm(ch)*10U, rgbNow);
      }
    }
    // Network callbacks may stamp fresh frames after the loop timestamp.
    leds.update(rgbNow);
#if defined(ARDUINO_ARCH_ESP32)
    // Never feed before the temperature/fan safety logic and communication tasks.
    if (watchdogArmed) esp_task_wdt_reset();
#endif
    delay(1);
}

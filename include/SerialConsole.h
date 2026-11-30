#pragma once

#include <Arduino.h>
#include "FanController.h"
#include "ArgbController.h"
#include "CoolingController.h"
class MqttBridge;
#include "NetworkRgbBridge.h"
#include "PcPowerController.h"
#include "PcStandbyPolicy.h"
#include "HardwareTemperature.h"
#include "TemperatureArgbSettings.h"
#include "TemperaturePaletteSettings.h"
#include "OfflineProfiles.h"
#include "AirflowAssistant.h"
#include "PortableMetadata.h"

class SerialConsole {
public:
    SerialConsole(Stream& serial, FanController& fans, ArgbController& leds, CoolingController& cooling, NetworkRgbBridge* wifi = nullptr, MqttBridge* mqtt = nullptr, PcPowerController* pc = nullptr, HardwareTemperature* hw = nullptr, TemperatureArgbSettings* temperatureArgb = nullptr, TemperaturePaletteSettings* temperaturePalette = nullptr, OfflineProfiles* profiles = nullptr, AirflowAssistant* airflow = nullptr);
    void begin();
    void poll();
    void resetInput() {size_=0;discardingLongLine_=false;resetBinary();}
    void cancelMetadataTransfer() {metadata_.cancelOwner(PortableMetadata::Owner::Console);}
    PortableMetadata& metadata() {return metadata_;}

private:
    enum class RxState : uint8_t { Text, Sync, Channel, CountLo, CountHi, Pixels, CrcLo, CrcHi, Discard };
    void handleLine(char* line);
    void updateStandby(uint32_t now);
    void printStandby(uint32_t now);
    void handleByte(uint8_t value);
    void resetBinary();
    static uint16_t crcByte(uint16_t crc, uint8_t value);
    void printStatus();
    void printHealth(uint8_t channel);
    void startSelfTest(uint32_t nowMs);
    void finishSelfTest();
    void printHelp();
    static bool parseByte(const char* token, uint8_t maximum, uint8_t& out);
    static bool parseU16(const char* token, uint16_t maximum, uint16_t& out);
    static bool parseU32(const char* token, uint32_t maximum, uint32_t& out);

    Stream& serial_;
    FanController& fans_;
    ArgbController& leds_;
    CoolingController& cooling_;
    NetworkRgbBridge* wifi_;
    MqttBridge* mqtt_;
    PcPowerController* pc_;
    PcStandbyPolicy standby_;
    HardwareTemperature* hw_;
    TemperatureArgbSettings* temperatureArgb_;
    TemperaturePaletteSettings* temperaturePalette_;
    OfflineProfiles* profiles_;
    AirflowAssistant* airflow_;
    PortableMetadata metadata_;
    bool selfTestActive_ = false;
    uint32_t selfTestStartMs_ = 0;
    uint32_t selfTestBasePulses_[board::kChannelCount] = {};
    uint8_t selfTestBasePwm_[board::kChannelCount] = {};
    FanController::Type selfTestBaseType_[board::kChannelCount] = {};
    char line_[240] = {}; // bounded hex-encoded SSID/PSK + MQTT auth tokens
    uint8_t size_ = 0;
    bool discardingLongLine_ = false;
    RxState rx_ = RxState::Text;
    uint8_t rgbChannel_ = 0;
    uint16_t rgbCount_ = 0;
    uint16_t rgbOffset_ = 0;
    uint16_t rgbCrc_ = 0xFFFF;
    uint16_t rgbReceivedCrc_ = 0;
    uint32_t rgbLastByteMs_ = 0;
    uint32_t rgbFrameStartMs_ = 0;
    uint8_t rgbBuffer_[board::kMaxArgbPixelsPerFrame * 3] = {};
};

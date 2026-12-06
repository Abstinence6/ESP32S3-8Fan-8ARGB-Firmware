#pragma once

#include <stdint.h>

// Reference pin assignment: ESP32-S3-DevKitC-1.
// IMPORTANT: Verify every GPIO against the exact module, board and schematic.
// GPIO19/20 remain for USB; GPIO26-32 for flash. GPIO43/44 are UART0
// unless explicitly using the Native USB application build.
// This user-specific mapping intentionally uses GPIO35-37 (only safe without
// Octal PSRAM/Flash) and GPIO46 (boot-strapping: check reset/flash wiring).
namespace board {

static constexpr uint8_t kChannelCount = 8;

// Dedicated LC25 PCB revision; its power stage and optocouplers differ from
// the older prototypes even though the fan/ARGB GPIO map is the same as R2.
#ifndef FANARGB_LC25_BOARD
#define FANARGB_LC25_BOARD 0
#endif
static constexpr bool kLc25 = (FANARGB_LC25_BOARD != 0);
// Physical LC25 connections, not automatic feature assignments.
static constexpr uint8_t kLc25PcPowerPin = 38;
static constexpr uint8_t kLc25PcSensePin = 43;
static constexpr uint8_t kLc25OneWirePin = 44;

// Native USB CDC/JTAG keeps application Serial off UART0. ROM/bootloader
// output can still drive GPIO43 at reset; external circuitry must tolerate it.
#if defined(FANARGB_NATIVE_USB_BUILD) && FANARGB_NATIVE_USB_BUILD
static constexpr bool kNativeUsbUartPins = true;
#else
static constexpr bool kNativeUsbUartPins = false;
#endif

// On WROOM-1-N16R8, GPIO35/36/37 are permanently wired to Octal PSRAM.
// The original PCB map routes all three to logical channel 2. They stay
// disabled by default. An opt-in build can use three *different* GPIOs only
// AFTER all three FAN2/ARGB2 signals are physically rewired and checked.
#ifndef FANARGB_N16R8_FAN2_REROUTED
#define FANARGB_N16R8_FAN2_REROUTED 0
#endif
#ifndef FANARGB_N16R8_SAFE
#define FANARGB_N16R8_SAFE 0
#endif
// Independent user-confirmed prototype routing, not the existing PCB.
#ifndef FANARGB_N16R8_PROTOTYPE
#define FANARGB_N16R8_PROTOTYPE 0
#endif
static constexpr bool kN16R8Prototype = (FANARGB_N16R8_PROTOTYPE != 0);
static constexpr bool kN16R8Safe = (FANARGB_N16R8_SAFE != 0);
static constexpr bool kN16R8Fan2Rerouted = (FANARGB_N16R8_FAN2_REROUTED != 0);
static_assert(!kN16R8Fan2Rerouted || kN16R8Safe,
              "FAN2 GPIO reroute is only valid with N16R8 flash/PSRAM safety enabled");
static_assert(!kN16R8Prototype || (kN16R8Safe && kN16R8Fan2Rerouted),
              "Prototype requires N16R8 safety and all eight remapped channels");
static_assert(!kLc25 || (kN16R8Prototype && kNativeUsbUartPins),
              "LC25 requires the N16R8 prototype R2 GPIO map and Native USB");
constexpr bool channelEnabled(uint8_t ch) {
    return ch < kChannelCount &&
        (!kN16R8Safe || ch != 1U || kN16R8Fan2Rerouted);
}
constexpr uint8_t enabledChannelMask() {
    return (kN16R8Safe && !kN16R8Fan2Rerouted) ? 0xFDU : 0xFFU;
}

// Two native ESP32-S3 GPIO per fan: one PWM and one tachometer input.
// For 2/3-pin, a qualified high-side switch controls +12 V.
// No automatic fan-type detection or GPIO expander. LC25's physical jumper
// can hold a 4-wire fan supply on; software still treats TYPE as TACH presence.
static constexpr uint8_t kDefaultFanType = 3;
// SAFETY INTERLOCK: enable only after bench validation of the actual power stage,
// including switching frequency, 12 V transient handling, inrush, TACH, and power-ON at reset.
// While false, 2/3-pin channels are held at 100% and reject lower duty.
#ifndef FAN_DC_PWM_VALIDATED
#define FAN_DC_PWM_VALIDATED 0
#endif
static constexpr bool kDcSupplyPwmValidated = (FAN_DC_PWM_VALIDATED != 0);
// User PCB routing: channel 1..8 is PWM / TACH / ARGB.
// On an opt-in, physically rewired N16R8 board: FAN2 PWM=GPIO11 (module pin 19),
// FAN2 TACH=GPIO8 (module pin 12), ARGB2=GPIO17 (module pin 10).
// These are suggested free digital GPIO, NOT proven connected on the user's PCB.
// Separate prototype routing: PWM2=17, TACH2=11, ARGB2=18, ARGB7=8.
// GPIO18 is occupied on the prototype and cannot be used for an NTC.
// GPIO35..37 remain unavailable to all peripheral roles on N16R8.
// GPIO46 (ARGB7) is a bootstrapping pin: external circuitry must not
// assert its level during reset/firmware-download mode.
// Validate actual ESP32-S3 module, RMT/NeoPixel waveforms, TACH pullups
// and 12 V high-side driver before powering fans or LED strips.
static constexpr uint8_t kFanPwmPins[kChannelCount] = {21, kN16R8Prototype ? 17 : (kN16R8Fan2Rerouted ? 11 : 35), 39, 42, 6, 16, 10, 14};
static constexpr uint8_t kFanTachPins[kChannelCount] = {47, kN16R8Prototype ? 11 : (kN16R8Fan2Rerouted ? 8 : 36), 40, 2, 5, 15, 9, 13};
static constexpr uint8_t kArgbDataPins[kChannelCount] = {48, kN16R8Prototype ? 18 : (kN16R8Fan2Rerouted ? 17 : 37), 41, 1, 4, 7, kN16R8Prototype ? 8 : 46, 12};
// C++11-compatible constexpr check (Arduino-ESP32 2.x may use gnu++11).
constexpr uint8_t pinAt(uint8_t index) {
    return index < kChannelCount ? kFanPwmPins[index] :
        index < 2 * kChannelCount ? kFanTachPins[index - kChannelCount] :
        kArgbDataPins[index - 2 * kChannelCount];
}
constexpr bool uniquePinsFrom(uint8_t first, uint8_t next) {
    return first >= 3 * kChannelCount ? true :
        next >= 3 * kChannelCount ? uniquePinsFrom(first + 1, first + 2) :
        (pinAt(first) <= 48 && pinAt(first) != pinAt(next) &&
         uniquePinsFrom(first, next + 1));
}
static_assert(uniquePinsFrom(0, 1), "PWM/TACH/ARGB GPIO assignments must be distinct");
static_assert(!kN16R8Fan2Rerouted || (
                  kFanPwmPins[1] == (kN16R8Prototype ? 17 : 11) &&
                  kFanTachPins[1] == (kN16R8Prototype ? 11 : 8) &&
                  kArgbDataPins[1] == (kN16R8Prototype ? 18 : 17) && enabledChannelMask() == 0xFF &&
                  kFanPwmPins[1] != 19 && kFanTachPins[1] != 20),
              "Opt-in FAN2 reroute must use verified non-PSRAM, non-USB GPIO");
static_assert(!kN16R8Prototype || kArgbDataPins[6] == 8, "Prototype ARGB7 must be GPIO8");
static_assert(kArgbDataPins[kChannelCount - 1] <= 48, "Last ARGB GPIO is invalid");
static constexpr uint16_t kArgbLedCounts[kChannelCount] = {30, 30, 30, 30, 30, 30, 30, 30};
// sACN: one universe per channel, up to 170 RGB pixels (510 DMX slots).
static constexpr uint16_t kMaxArgbPixelsPerFrame = 170;
// Total ARGB budget across all eight channels; LC25 has a 3 A 5 V rail budget.
static constexpr uint16_t kMaxArgbPowerBudgetMa = kLc25 ? 3000 : 20000;
static constexpr uint32_t kSerialBaud = 921600;

// Supply PWM for 2/3-wire fans is NOT the 25 kHz control pin for 4-wire fans.
// First-boot defaults are 250 Hz in standard/unvalidated builds and 1000 Hz
// in the N16R8 DC build. LC25 uses only 25 kHz. Runtime frequency is global
// and stored in NVS, subject to the selected board's frequency policy.
// Higher frequency increases MOSFET
// switching losses, so the power stage MUST be checked for heating/spikes.
#ifndef FAN_SUPPLY_PWM_HZ
#if FANARGB_LC25_BOARD
#define FAN_SUPPLY_PWM_HZ 25000
#else
#define FAN_SUPPLY_PWM_HZ 250
#endif
#endif
static_assert(FAN_SUPPLY_PWM_HZ > 0 && FAN_SUPPLY_PWM_HZ <= UINT32_MAX,
              "DC supply PWM frequency must be a positive uint32 Hz value");
static_assert(!kLc25 || FAN_SUPPLY_PWM_HZ == 25000,
              "The LC25 filter requires the dedicated 25000 Hz profile");
static constexpr uint32_t kFanPwmFrequencyHz = FAN_SUPPLY_PWM_HZ;
static constexpr uint32_t kMinValidRpm = 60;
static constexpr uint32_t kMaxValidRpm = 25000;
static constexpr uint8_t kFanPwmResolutionBits = 8;
static constexpr uint8_t kTachPulsesPerRevolution = 2;
static constexpr uint32_t kRpmUpdateMs = 1000;

// MUST match the final tested high-side gate-drive circuit! An ULN2803
// pulling a P-MOSFET gate low is active HIGH at the ESP GPIO.
// No firmware polarity setting can guarantee 12 V during reset; hardware must.
static constexpr bool kPwmDriverInverts = false;
static constexpr uint8_t kInitialFanPercent = 100; // fail-safe full speed

static constexpr uint8_t kInitialArgbBrightness = 64; // 0..255
static constexpr uint32_t kArgbFrameMs = 40; // up to 25 FPS, updates strips sequentially


// Optional motherboard PWR_SW + 3.3 V power-indicator interface.
// Deliberately NO pin default: GPIO1 is already ARGB1; many ESP32-S3
// variants reserve other pins for flash/PSRAM, USB or bootstrapping.
#ifndef PC_POWER_ENABLED
#define PC_POWER_ENABLED 0
#endif
#ifndef PC_POWER_GPIO
#define PC_POWER_GPIO -1
#endif
#ifndef PC_SENSE_GPIO
#define PC_SENSE_GPIO -1
#endif
static constexpr int kPcPowerPin = PC_POWER_GPIO;
static constexpr int kPcSensePin = PC_SENSE_GPIO;
// LC25 U5 is driven through a resistor into its LED anode (cathode GND).
// U6 pulls PLED sense LOW when the PC is on. Legacy interfaces retain their
// open-drain active-low pulse and active-high sense behavior.
static constexpr bool kPcPowerActiveHigh = kLc25;
static constexpr bool kPcPowerOpenDrain = !kLc25;
static constexpr bool kPcSenseActiveHigh = !kLc25;
#if PC_POWER_ENABLED
static_assert(!kLc25 || (kPcPowerPin == kLc25PcPowerPin && kPcSensePin == kLc25PcSensePin),
              "LC25 PC interface is physically wired to GPIO38 output / GPIO43 sense");
static_assert(kPcPowerPin >= 0 && kPcPowerPin <= 48 &&
              kPcSensePin >= 0 && kPcSensePin <= 48 &&
              kPcPowerPin != kPcSensePin, "PC power requires two distinct assigned ESP32-S3 GPIOs");
constexpr bool reservedPcGpio(int pin, bool sense) {
    // GPIO43 must never drive the active-low motherboard power button:
    // ROM/bootloader UART TX can pulse it before application init.
    if (pin == 0 || pin == 3 || pin == 19 || pin == 20 ||
        (pin == 43 && (!kNativeUsbUartPins || !sense)) ||
        (pin == 44 && !kNativeUsbUartPins) || pin == 45 || pin == 46 ||
        (pin >= 26 && pin <= 32) || (pin >= 35 && pin <= 37)) return true;
    for (uint8_t i = 0; i < kChannelCount; ++i) {
        if (pin == kFanPwmPins[i] || pin == kFanTachPins[i] || pin == kArgbDataPins[i])
            return true;
    }
    return false;
}
static_assert(!reservedPcGpio(kPcPowerPin, false) && !reservedPcGpio(kPcSensePin, true),
              "PC power pins conflict with reserved GPIOs or fan/ARGB outputs");
#endif

// Optional local DS18B20 OneWire probe, powered from 3.3V (not 5V).
// Disabled until the physical ESP32-S3 variant and a spare GPIO are checked.
// Temporarily disable all local sensors, including NVS-selected DS18B20/NTC.
#ifndef FANARGB_LOCAL_SENSORS_ENABLED
#define FANARGB_LOCAL_SENSORS_ENABLED 0
#endif
#ifndef HARDWARE_TEMP_ENABLED
#define HARDWARE_TEMP_ENABLED 0
#endif
#ifndef HARDWARE_TEMP_GPIO
#define HARDWARE_TEMP_GPIO -1
#endif
constexpr int kHardwareTempPin = HARDWARE_TEMP_GPIO;
constexpr bool freeAuxPin(int pin, uint8_t index = 0) {
    return index < 3 * kChannelCount
        ? (pinAt(index) != pin && freeAuxPin(pin, index + 1))
        : true;
}
constexpr bool allowedAuxPin(int pin) {
    return pin >= 0 && pin <= 48 && pin != 0 && pin != 3 &&
        (!kLc25 || pin == kLc25OneWirePin) &&
        pin != 19 && pin != 20 &&
        ((pin != 43 && pin != 44) || kNativeUsbUartPins) &&
        pin != 45 && pin != 46 &&
        !(pin >= 26 && pin <= 32) && !(pin >= 35 && pin <= 37) &&
        freeAuxPin(pin);
}
#if HARDWARE_TEMP_ENABLED
static_assert(allowedAuxPin(kHardwareTempPin),
              "DS18B20 GPIO reserved, occupied, or unavailable");
#if PC_POWER_ENABLED
static_assert(kHardwareTempPin != kPcPowerPin &&
              kHardwareTempPin != kPcSensePin,
              "DS18B20 conflicts with PC power pins");
#endif
#endif

} // namespace board

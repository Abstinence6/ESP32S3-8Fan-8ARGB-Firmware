#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
out="$(mktemp)"
trap 'rm -f "$out"' EXIT
g++ -std=c++17 -Wall -Wextra -Werror -DFAN_DC_PWM_VALIDATED=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp src/main.cpp test/native/test_main.cpp -o "$out"
"$out"

# Portable metadata storage and transactional NVS failure handling.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude test/native/test_portable_metadata.cpp -o "$out"
"$out"

# Learned starting/running duty, verified stop, NVS and auto control.
g++ -std=c++17 -Wall -Wextra -Werror -DFAN_DC_PWM_VALIDATED=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  test/native/test_fan_start_threshold.cpp -o "$out"
"$out"

# Pump verification and fail-on behavior in DC-locked and DC-qualified builds.
for dc in 0 1; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 -DFAN_DC_PWM_VALIDATED="$dc" \
    -Itest/native/mock -Iinclude test/native/mock/Arduino.cpp src/FanController.cpp \
    src/CoolingController.cpp test/native/test_pump.cpp -o "$out"
  "$out"
done
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_pump_protocol.cpp -o "$out"
"$out"

# Benchmark lease acquisition is only wired into the native harness. Test
# controller behavior unlocked, DC-locked, and with the default test gate off.
for mode in enabled dc_locked gate_off; do
  dc=1; benchmark=1
  case "$mode" in dc_locked) dc=0;; gate_off) benchmark=0;; esac
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_BENCHMARK_LEASE_NATIVE_TEST="$benchmark" \
    -DFANARGB_N16R8_SAFE=1 -DFAN_DC_PWM_VALIDATED="$dc" -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
    test/native/test_benchmark_lease.cpp -o "$out"
  "$out"
done
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_BENCHMARK_LEASE_NATIVE_TEST=1 \
  -DFANARGB_N16R8_SAFE=1 -DFANARGB_N16R8_FAN2_REROUTED=1 -DFAN_DC_PWM_VALIDATED=1 \
  -Itest/native/mock -Iinclude test/native/mock/Arduino.cpp src/FanController.cpp \
  src/ArgbController.cpp src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_benchmark_routes.cpp -o "$out"
"$out"

# Persistent offline cooling and RGB profiles, including NVS rollback.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp test/native/test_offline_profiles.cpp -o "$out"
"$out"

# Passive user-calibrated airflow/pressure tendency estimator.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp \
  test/native/test_airflow.cpp -o "$out"
"$out"

# Independent PID gains NVS; reject unqualified fan/driver/TACH.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  test/native/test_pid_gains.cpp -o "$out"
"$out"

# Predictive cooling and intake/exhaust: NVS settings, stale power and guard.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  test/native/test_cooling_assist.cpp -o "$out"
"$out"

# Manual commands must obey the thermal/sensor arbiter even with a
# bench-validated DC driver; default builds still prohibit partial power.
g++ -std=c++17 -Wall -Wextra -Werror -DFAN_DC_PWM_VALIDATED=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  test/native/test_manual_safety.cpp -o "$out"
"$out"

# Regression: 8 x 170 full-white RGB must not overflow 32-bit current math.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_argb_budget.cpp -o "$out"
"$out"

# LC25's 3 A ceiling, NVS isolation and shared USB/LAN command validation;
# compile the same behavior tests for legacy hardware to retain its 20 A limit.
for lc25 in 0 1; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_LC25_BOARD="$lc25" \
    -DFANARGB_NATIVE_USB_BUILD=1 -DFANARGB_N16R8_SAFE=1 \
    -DFANARGB_N16R8_FAN2_REROUTED=1 -DFANARGB_N16R8_PROTOTYPE=1 \
    -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
    src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
    src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
    test/native/test_lc25_argb_budget.cpp -o "$out"
  "$out"
done

# Verify safety interlock in the unmodified default (FAN_DC_PWM_VALIDATED=0).
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp test/native/test_dc_guard.cpp -o "$out"
"$out"

# Operational safety in the as-shipped default with an unvalidated DC key.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_operational_safety.cpp -o "$out"
"$out"

# MQTT command routing and safe NVS configuration (no ESP hardware needed).
for validated in 0 1; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFAN_DC_PWM_VALIDATED="$validated" -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
    src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp src/PcPowerController.cpp \
    test/native/test_mqtt.cpp -o "$out"
  "$out"
done

# Master HA switches: test qualified and locked DC builds independently.
for validated in 0 1; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFAN_DC_PWM_VALIDATED="$validated" -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
    src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp src/PcPowerController.cpp \
    test/native/test_master_controls.cpp -o "$out"
  "$out"
done

# NVS v3->v4 migration and corrupt saved data.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  test/native/test_migration.cpp -o "$out"
"$out"

# PC PWR_SW is opt-in: use two compile-time checked pins and a fake 3.3V status.
g++ -std=c++17 -Wall -Wextra -Werror -DPC_POWER_ENABLED=1 \
  -DPC_POWER_GPIO=33 -DPC_SENSE_GPIO=34 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/PcPowerController.cpp \
  test/native/test_pc_power.cpp -o "$out"
"$out"

# DS18B20 is disabled until a verified free GPIO is set explicitly.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  src/HardwareTemperature.cpp test/native/test_hw_temp.cpp -o "$out"
"$out"

# NTC conversion, local mapping, NVS and ADC failure safety.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
  src/HardwareTemperature.cpp test/native/test_ntc.cpp -o "$out"
"$out"

# Read/write pin mapping with NVS CRC; reject reserved/duplicate GPIO.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp test/native/test_pinmap.cpp -o "$out"
"$out"

# Runtime reassignment: no PWM/TACH/ARGB hardware is attached to freed pins.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/PcPowerController.cpp src/HardwareTemperature.cpp \
  src/NetworkRgbBridge.cpp src/MqttBridge.cpp test/native/test_gpio_roles.cpp -o "$out"
"$out"

# Repeat GPIO role tests with the operational Native USB R2 pin map.
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_NATIVE_USB_BUILD=1 \
  -DFANARGB_N16R8_SAFE=1 -DFANARGB_N16R8_FAN2_REROUTED=1 -DFANARGB_N16R8_PROTOTYPE=1 \
  -DFANARGB_LOCAL_SENSORS_ENABLED=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/PcPowerController.cpp src/HardwareTemperature.cpp \
  src/NetworkRgbBridge.cpp src/MqttBridge.cpp test/native/test_gpio_roles.cpp -o "$out"
"$out"

# Per-channel custom 4..8 temperature palette persists across firmware restarts.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp test/native/test_temp_palette.cpp -o "$out"
"$out"

# Safety overlay wins over OpenRGB/Off without violating global ARGB power budget.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/ArgbController.cpp \
  test/native/test_argb_warning.cpp -o "$out"
"$out"

# Nonblocking native RGB effects, explicit scene NVS and safety overlay.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/ArgbController.cpp \
  test/native/test_argb_effects.cpp -o "$out"
"$out"

# Four-band audio visualization is device-rendered; numeric input TTL is strict.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/ArgbController.cpp \
  test/native/test_argb_audio.cpp -o "$out"
"$out"

# Source-reactive LED modes, local fallback, stale telemetry, NVS and current guard.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/ArgbController.cpp \
  test/native/test_argb_reactive.cpp -o "$out"
"$out"

# Per-channel brightness is persisted independently of external RGB frames.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/ArgbController.cpp \
  test/native/test_argb_brightness.cpp -o "$out"
"$out"

# NVS temperature ARGB: serial commands, power-cycle persistence,
# transaction rollback and corruption fallback.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_temperature_argb.cpp -o "$out"
"$out"

# USB provisioning and readback: secrets never echoed; NVS persisted.
g++ -std=c++17 -Wall -Wextra -Werror -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_device_config.cpp -o "$out"
"$out"

# N16R8 Octal PSRAM: compile and run actual controllers with channel 2
# forbidden. Tests check no FAN2 PWM/TACH hardware or ARGB strip is touched.
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
  -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp test/native/test_n16r8_safe.cpp -o "$out"
"$out"

# User-validated DC build must retain channel-2 isolation and all fault guards.
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
  -DFAN_DC_PWM_VALIDATED=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp test/native/test_n16r8_safe.cpp -o "$out"
"$out"

# Dedicated physical-rewire candidate: all 8 channels work without using
# N16R8 Octal PSRAM pins. Verify both DC-locked and DC-qualified variants.
for dc in 0 1; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
    -DFANARGB_N16R8_FAN2_REROUTED=1 -DFAN_DC_PWM_VALIDATED="$dc" \
    -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
    src/CoolingController.cpp test/native/test_n16r8_rerouted.cpp -o "$out"
  "$out"
done

# Runtime PWM must preserve duty and fail safe on any timer/rollback failure,
# including DC-locked builds and boards where logical FAN2 remains disabled.
for dc in 0 1; do
  for rerouted in 0 1; do
    g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
      -DFANARGB_N16R8_FAN2_REROUTED="$rerouted" -DFAN_DC_PWM_VALIDATED="$dc" \
      -Itest/native/mock -Iinclude test/native/mock/Arduino.cpp src/FanController.cpp \
      test/native/test_fan_pwm_runtime.cpp -o "$out"
    "$out"
  done
done

# Both deployed first-boot defaults restore the saved global frequency and
# invalidate calibration safely through partial NVS and hardware failures.
for hz in 250 1000; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
    -DFANARGB_N16R8_FAN2_REROUTED=1 -DFAN_DC_PWM_VALIDATED=1 \
    -DFAN_SUPPLY_PWM_HZ="$hz" -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/CoolingController.cpp \
    test/native/test_fan_pwm_settings.cpp -o "$out"
  "$out"
done

# Real serial routing, discovery and strict FANPWM argument validation.
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
  -DFANARGB_N16R8_FAN2_REROUTED=1 -DFAN_DC_PWM_VALIDATED=1 \
  -DFAN_SUPPLY_PWM_HZ=1000 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_fan_pwm_protocol.cpp -o "$out"
"$out"

# Verify both shipped defaults and a 25 kHz build above the former test range.
# All 8 remapped N16R8 channels must receive the requested LEDC frequency;
# duty, startup 100%, native USB GPIO map and DC protections stay unchanged.
for hz in 250 1000 25000; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
    -DFANARGB_N16R8_FAN2_REROUTED=1 -DFAN_DC_PWM_VALIDATED=1 \
    -DFAN_SUPPLY_PWM_HZ="$hz" -DEXPECT_PWM_HZ="$hz" \
    -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp \
    test/native/test_fan_pwm_frequency.cpp -o "$out"
  "$out"
done

# Independent prototype GPIO profile, isolated NVS and both DC guard variants.
for dc in 0 1; do
  g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_N16R8_SAFE=1 \
    -DFANARGB_N16R8_FAN2_REROUTED=1 -DFANARGB_N16R8_PROTOTYPE=1 \
    -DFAN_DC_PWM_VALIDATED="$dc" -Itest/native/mock -Iinclude \
    test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
    test/native/test_n16r8_prototype.cpp -o "$out"
  "$out"
done

# LC25 PCB: fixed design frequency, isolated hardware-specific NVS and a
# locked DC interlock. The default frequency comes from the board profile.
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_LC25_BOARD=1 \
  -DFANARGB_NATIVE_USB_BUILD=1 -DFANARGB_N16R8_SAFE=1 \
  -DFANARGB_N16R8_FAN2_REROUTED=1 -DFANARGB_N16R8_PROTOTYPE=1 \
  -DFANARGB_LOCAL_SENSORS_ENABLED=1 -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/FanController.cpp src/ArgbController.cpp \
  src/CoolingController.cpp src/NetworkRgbBridge.cpp src/MqttBridge.cpp \
  src/PcPowerController.cpp src/HardwareTemperature.cpp src/SerialConsole.cpp \
  test/native/test_lc25_profile.cpp -o "$out"
"$out"

# Actual LC25 optocoupler polarities differ from the legacy PC interface.
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_LC25_BOARD=1 \
  -DFANARGB_NATIVE_USB_BUILD=1 -DFANARGB_N16R8_SAFE=1 \
  -DFANARGB_N16R8_FAN2_REROUTED=1 -DFANARGB_N16R8_PROTOTYPE=1 \
  -Itest/native/mock -Iinclude test/native/mock/Arduino.cpp \
  src/PcPowerController.cpp test/native/test_pc_power_lc25.cpp -o "$out"
"$out"

# Recovery policy and the actual worker/mailbox boundary: a stalled broker
# cannot block main-side configuration or apply obsolete/expired commands.
g++ -std=c++17 -Wall -Wextra -Werror -Iinclude test/native/test_wifi_recovery.cpp -o "$out"
"$out"
g++ -std=c++17 -Wall -Wextra -Werror -pthread -Iinclude test/native/test_mqtt_worker.cpp -o "$out"
"$out"

# Compile the real ESP32 Wi-Fi path against a narrow driver/socket boundary.
# Models 2.0.17 first-retry and AUTH_EXPIRE behavior, without replacing the FSM.
g++ -std=c++17 -Wall -Wextra -Werror -DARDUINO_ARCH_ESP32 \
  -Itest/native/network_mock -Itest/native/mock -Iinclude \
  test/native/mock/Arduino.cpp src/ArgbController.cpp src/NetworkRgbBridge.cpp \
  test/native/test_network_rgb_recovery.cpp -o "$out"
"$out"

# SDK mDNS semaphore waits are confined to a separate worker as well.
g++ -std=c++17 -Wall -Wextra -Werror -pthread -Iinclude test/native/test_lan_discovery_worker.cpp -o "$out"
"$out"

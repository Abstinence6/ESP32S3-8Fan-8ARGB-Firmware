# 2-pin and 3-pin only: DC supply switching

Firmware v5 **does not implement a 4-pin PWM signal**. Per fan: one 12 V
high-side switched power output and one optional TACH input, for a total of
16 native GPIO for fans plus eight ARGB data outputs. No MCU I/O expander or
fan-type auto-detector is required. `TYPE <channel> 2|3` only configures whether
TACH is expected. New and migrated profiles default to type 3.

## Electrical design constraints

```text
           +12 V --- [qualified HIGH-SIDE switch] --- FAN +12 V
                             ^                          |
ESP32 PWM GPIO --- [safe 3.3 V -> 12 V gate drive]       MOTOR
ESP32 GND ---------------------------------------- FAN GND
ESP32 TACH GPIO <---- [pull-up to 3.3 V] --------- FAN TACH (3-pin only)
```

**NEVER connect fan TACH directly to 12 V.** TACH open collector generally
requires pull-up to 3.3 V with a suitable resistor. Ground must be continuous
for tach measurement: do not PWM the fan's return/GND pin.

**No fan power stage has been validated on a real PCB.** Firmware keeps all
2/3-pin channels at 100% duty when `FAN_DC_PWM_VALIDATED=0` (shipping default).
It rejects 0..99% requests from Serial, the Windows GUI, MQTT and PID. A
compile-time flag is **not** a hardware-safety guarantee.

The reference power waveform is **250 Hz, 8-bit** for testing with a selected
high-side driver, not the 25 kHz control waveform used by 4-pin fans. Do **not**
assert `FAN_DC_PWM_VALIDATED=1` without validating switch turn-on/off times,
peak starting current, MOSFET heat, fan noise and startup, supply transients,
TACH integrity and the fan's full supply voltage during reset/MCU power loss.
Polarity is configured in `BoardConfig.h` (`kPwmDriverInverts=false` for
ESP-output HIGH -> ULN2803 sink -> P-channel MOSFET ON). A simple ULN2803 +
P-MOSFET with a gate pull-up typically **turns fan power OFF at MCU reset**:
that wiring is NOT fail-safe by itself. A separate, validated hardware
power-ON-at-reset arrangement is mandatory for critical cooling.

The Windows app can apply and persist a shared frequency across the full
LEDC hardware range for all fan outputs on firmware advertising `FAN_PWM_NVS=1`.
The permitted range is calculated from the timer clock, resolution and divider,
then reported to the app; there is no separate fan-frequency test-range clamp. Standard builds
default to 250 Hz; N16R8 DC builds default to 1000 Hz. This setting does not
unlock a DC-locked build. Changing frequency invalidates RPM calibration and
PID; recalibrate at the chosen frequency. See the
[runtime frequency protocol](PROTOCOL.md#runtime-fan-pwm-frequency).

## Feedback rules

- `2-pin`: RPM is always unavailable (reported as zero). No RPM-based PID,
  calibration or TACH stall detection is possible; current/fault telemetry
  needs additional hardware if required.
- `3-pin`: TACH may be unreliable under chopped 12 V power. Firmware rejects
  implausible RPM samples and reports `TACH_VALID`, but that alone does not
  prove electrical correctness. Test scope captures at the intended PWM range.
- Calibration invalidates old RPM tables on firmware migration to v5.
- A missing PC/MQTT temperature still forces 100% demand after 10 s in every
  firmware mode. At reset, only correctly designed hardware can deliver power.

## Dedicated pump mode (opt-in)

A pump is a **control role**, not a new connector type. It requires an enabled
PWM/TACH pair and `TYPE 3`. `PUMP_NVS=1` means the firmware supports the role;
it does **not** qualify a board, connector or pump. Provision only after
validating the exact pump and power stage for supply voltage, steady and inrush
current, MOSFET/filter heating, transients, TACH levels/PPR and noise, run duty
at the **active** switching frequency, and fail-ON behavior at reset. Never use
this as a 4-wire pump control interface or chop the supply of a pump not rated
for it. `DC_READY=0` allows only `RUN_PWM=100`, with the same TACH checks; even
100% requires electrical qualification. LC25 retains its fixed 25 kHz profile
and locked partial-duty interlock.

- On boot, provisioning, unpause or fault reset: command 100% for at least
  four seconds; require a fresh, valid TACH window measured after that start
  at or above `MIN_RPM` before reducing duty. No observed edges is a failure,
  not an exemption. The firmware then applies the commissioned `RUN_PWM` if
  thermal telemetry and hardware allow it. This is a fixed running duty with
  a monitored RPM floor, not PID control and not proof of coolant flow.
- A missing, stale, implausible or below-floor TACH window after startup
  immediately commands 100% on the control tick and latches a pump fault.
  No power cycling, automatic re-arm or ordinary fan stall retry. Fix the
  cause before an explicit reset; a reboot also rechecks from full duty.
  Missing temperature telemetry or overheat independently forces 100%,
  regardless of any configured ordinary fan reserve. All of these are
  commanded duty, not an electrical guarantee or a substitute for a separate
  flow/thermal shutdown protection.
- Per-channel off/duty, auto/fixed RPM, calibration, and cooling curves
  (including offline and leased profiles) do not control a pump. The **explicit
  global master OFF and configured PC standby** can still stop it if the
  existing whole-device safety checks pass, including DC qualification,
  completed pump startup, no latched fault, and safe temperatures or the
  existing trusted-PLED exception. An actual stop suspends TACH faulting;
  resumed power starts a new verification. Do not configure a global stop or
  standby for a system that requires continuous circulation through those states.
- Pump settings have separate versioned, checksummed per-channel NVS records;
  existing fan records are unchanged. Enrollment is bound to PWM/TACH GPIOs,
  PPR and PWM frequency. A recognized but corrupt/incompatible record blocks
  ordinary control and leaves an existing enabled output at 100%; it never
  enables a deliberately unassigned GPIO. Disconnect/unpower the pump before
  removing the role to rewire or change switching conditions. Do not downgrade
  to firmware without `PUMP_NVS=1` with a pump still attached: older firmware
  ignores the pump role and can apply ordinary fan settings.

See [pump provisioning and Windows readback](PROTOCOL.md#dedicated-pump-mode),
[PCB_NEXT.md](PCB_NEXT.md), and [MQTT.md](MQTT.md).

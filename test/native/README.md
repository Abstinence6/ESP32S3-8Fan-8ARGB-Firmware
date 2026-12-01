# Native smoke tests

Run from the project root:

```sh
bash test/native/run.sh
python -m unittest discover -s pc_app/tests -v
```

The C++ runner builds the firmware source files (with lightweight mocks for Arduino, Adafruit NeoPixel and Preferences). It tests initial PWM, inversion, RPM, automatic fan curves, sensor loss full-speed fail-safe, calibration, NVS persistence across simulated reboots and malformed Serial commands. Python tests validate LibreHardwareMonitor sensor tree parsing and curve/temperature protocol framing.

These are **host smoke tests**, not an actual ESP32-S3 build or electrical validation. GitHub Actions runs the PlatformIO cross-compiler. Hardware behavior, fan stall/current, thermals and signal integrity require bench testing.

The LC25 tests exercise its fixed 25 kHz policy through initial hardware setup,
stored settings and the serial protocol. They check restoration of an invalid
1 kHz record, storage-failure behavior, separation from old prototype GPIO and
sensor settings, and the default DC interlock. A separate LC25 PC-control test
checks inactive-before-output initialization, active-high optocoupler pulses,
active-low PLED debounce and immediate revocation of standby trust. The legacy
PC-control and PWM tests still run with their original board profiles.
LC25 also rejects runtime and saved GPIO maps that repurpose the connected PC
optocouplers, accepts only the physical PC pin pair, and limits OneWire to its
GPIO44 connector or disabled.

The runner compiles an additional safety-guard executable **without** `FAN_DC_PWM_VALIDATED`: 2/3-pin channels must be clamped at 100% with unvalidated smart keys, and unsupported 4-pin mode is rejected. Other native tests use the compile-time validation switch as a test fixture; firmware profiles default to 0 except the explicit `_dc_validated` environments for previously qualified power stages. LC25 remains locked. The N16R8 isolation test runs both with and without DC validation; the validated variant also verifies partial duty, zero-duty requests under stale/overheated/faulted conditions, and stall fault latching without enabling channel 2 or auxiliary GPIO features.

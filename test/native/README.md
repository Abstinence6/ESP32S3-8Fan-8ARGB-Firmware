# Native smoke tests

Run from the project root:

```sh
bash test/native/run.sh
python -m unittest discover -s pc_app/tests -v
```

The C++ runner builds the firmware source files (with lightweight mocks for Arduino, Adafruit NeoPixel and Preferences). It tests initial PWM, inversion, RPM, automatic fan curves, sensor loss full-speed fail-safe, calibration, NVS persistence across simulated reboots and malformed Serial commands. Python tests validate LibreHardwareMonitor sensor tree parsing and curve/temperature protocol framing.

These are **host smoke tests**, not an actual ESP32-S3 build or electrical validation. GitHub Actions runs the PlatformIO cross-compiler. Hardware behavior, fan stall/current, thermals and signal integrity require bench testing.

For the Waveshare C6-Zero strip regression, run `bash test/native/run_c6_pinned_neo.sh` with the PlatformIO directory for Adafruit NeoPixel 1.15.2. It compiles the real library and console, reproduces two dropped-output cases with the old backend, then uses the UART and native USB build flags to verify the GRB timing symbols submitted to the stubbed ESP-IDF driver. `test_light_c6_runtime_pins.py` covers all eight pins, boot-off, binary RGB, the limiter, retries, and coexistence with GPIO8 on both transports. Neither test measures optical output.

For the C6 LAN and direct RGB host checks (requires a POSIX host), run:

```sh
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_TEST_C6_LOOPBACK -Isrc/Light \
  test/native/test_light_c6_lan.cpp src/Light/C6Lan.cpp -o "$TMPDIR/c6-lan-test"
"$TMPDIR/c6-lan-test"
g++ -std=c++17 -Wall -Wextra -Werror -DFANARGB_LIGHT_C6=1 -DFANARGB_TEST_C6_RGB_SOCKET \
  -DFANARGB_TEST_C6_DDP_PORT=44048 -DFANARGB_TEST_C6_SACN_PORT=45568 \
  -Iinclude -Isrc/Light -Itest/native/mock test/native/test_light_c6_direct_rgb.cpp \
  src/Light/C6DirectRgb.cpp src/Light/C6Lan.cpp src/ArgbController.cpp src/Light/C6PinConfig.cpp \
  src/Light/C6Ota.cpp test/native/mock/Arduino.cpp -o "$TMPDIR/c6-rgb-test"
"$TMPDIR/c6-rgb-test"
LIGHT_C6_LAN_TEST=1 PYTHONPATH=/path/to/patched/main-pc \
  python -m unittest test.python.test_light_c6_lan
```

Use a writable `TMPDIR` and unused loopback UDP ports. These exercises use real loopback TCP/UDP and the production route/lease logic with mock ARGB outputs; they do not transmit to a device or verify radio/mDNS delivery. `python -m unittest test.python.test_light_c6_effects` additionally exercises effects, the current budget and USB session changes together with production direct RGB leases on both console transports. The runtime-pin test covers debounced power LED input, rejection of PC actions, and high-impedance power-switch pin mode.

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

The ARGB budget regression is compiled for LC25 and a legacy profile. It checks
the LC25 3 A total ceiling and 2 A fallback, independent CRC-valid 20 A saved
records, isolated NVS namespaces, atomic rejection of over-limit runtime
requests and failed writes, and the shared USB/LAN command handler. It also
inspects rendered NeoPixel bytes for eight 170-pixel full-white strips at 3 A.
An observer checks aggregate current after every `show()` when a white frame
moves from channel 8 to channel 1, when the budget decreases, and when a lit
strip is shortened. Normal updates send at most one strip and a capped strip
eventually retries; a failed NVS write sends no frames.
The LAN case supplies decoded command bytes to the real handler; it does not
test ESP socket transport. The legacy 20 A maximum remains covered.

The runner compiles an additional safety-guard executable **without** `FAN_DC_PWM_VALIDATED`: 2/3-pin channels must be clamped at 100% with unvalidated smart keys, and unsupported 4-pin mode is rejected. Other native tests use the compile-time validation switch as a test fixture; firmware profiles default to 0 except the explicit `_dc_validated` environments for previously qualified power stages. LC25 remains locked. The N16R8 isolation test runs both with and without DC validation; the validated variant also verifies partial duty, zero-duty requests under stale/overheated/faulted conditions, and stall fault latching without enabling channel 2 or auxiliary GPIO features.

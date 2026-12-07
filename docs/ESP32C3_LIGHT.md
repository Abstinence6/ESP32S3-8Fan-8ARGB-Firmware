# ESP32-C3 Light firmware

This standalone target serves the **PC Light app over USB serial**. The browser and its loopback HTTP server run on the PC, not the ESP. This is neither an ESP32-S3 update nor an image for an identified PCB. No fans, pump, TACH/RPM, cooling telemetry/control, PC power, Wi-Fi, MQTT, network RGB, OTA, or firmware web UI are built into the C3 application. `WIFI CONFIG?` is a compatibility read returning disabled/disconnected. The stock Light app uses the ASCII wire protocol; legacy binary/OpenRGB streaming is not implemented.

## Select the USB connection

| PlatformIO environment | Application `Serial` | Connector to use |
| --- | --- | --- |
| `esp32c3_light` | UART0, 921600 baud (TX GPIO21, RX GPIO20 on the reference board) | USB-to-UART bridge, including the stock ESP32-C3-DevKitM-1 micro-USB connector |
| `esp32c3_light_native_usb` | C3 hardware USB Serial/JTAG (CDC) | Connector actually wired to GPIO18 (D−) and GPIO19 (D+) |

Both use PlatformIO's `esp32-c3-devkitm-1` (4 MB flash) as a build reference only. Match the exact module, flash, board connector and schematic before considering flashing. The application image is `.pio/build/<environment>/firmware.bin` (application offset `0x10000` with this partition layout). A full image is a different file starting at `0x0`, including a bootloader at `0x0`, partition table at `0x8000`, and initial OTA data at `0xe000`. A full image does not preserve existing NVS. Do not use the ESP32-S3 updater/package for these images.

References: Espressif's [DevKitM-1 user guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c3/esp32-c3-devkitm-1/user_guide.html) and [C3 GPIO reference](https://docs.espressif.com/projects/esp-idf/en/v4.4.8/esp32c3/api-reference/peripherals/gpio.html).

## Provision only verified pins

Generic builds assign **no ARGB or sensor pin**. They accept the Light handshake but report all eight logical zones unavailable (`LEDS=0`). They do not use the reference board's GPIO8 RGB LED. No serial command, NVS record, or layout mask can assign GPIOs.

To commission a specific board, set `LIGHT_ARGB_GPIOS` to eight comma-separated GPIO numbers in logical channel order and/or `LIGHT_DS18_GPIO` to one verified OneWire data GPIO. `-1` means unassigned. For a local custom PlatformIO environment, extend the desired transport and append the flags to its existing `build_flags` (e.g. `${env:esp32c3_light.build_flags}`). Do not copy pins from the S3 firmware. The build rejects incomplete maps, duplicates, and collisions between the sensor and an ARGB output. Only GPIO0, 1, 3–7, and 10 are candidates in these generic builds; this excludes straps GPIO2/8/9, GPIO11 and flash pins, native USB, and UART0 regardless of transport. **A candidate is not a recommendation**: verify that it is exposed, not used by the actual board or its external JTAG, and connected only to the intended circuit.

ARGB uses the existing 800 kHz GRB strip driver, with up to 170 pixels per provisioned channel and a default approximate 2 A LED budget. Check strip type, count, data-level interface, ground and independent power/protection before testing. The budget is a firmware estimate, not electrical protection. For OneWire use externally powered DS18B20 probes and a pull-up appropriate to the verified 3.3 V bus. Up to eight DS18B20 ROMs are enumerated at boot; reconnecting a new probe requires reboot. `HTLIST?` and `HTEMP?` return legacy readback (unsigned deci-C); unconfigured, missing, disconnected, or out-of-range readings are not presented as valid temperatures. NTC is not supported. The current browser app's Sensors tab is PC-side (NWinfo); it does not poll the controller's DS18B20 console commands.

## Light compatibility and layout initialization

The PC Light app can read all eight zone records, control provisioned strips (solid, rainbow, off, brightness, count and reversal), use native effects, set/start/stop and save spatial groups, identify/calibrate a channel, and read/update a valid portable layout snapshot. Lighting configuration/boot scenes and opaque layout metadata persist separately; saving layout metadata does not apply effects or reassign hardware.

On fresh NVS, Light correctly reports layout as supported but read-only until seeded. This target does not seed a synthetic layout. To explicitly initialize it from an **existing portable metadata document** exported/captured from the user's settings, stop Light and any other serial owner first. This example uses the existing PC Light modules and `pyserial`, checks the firmware target, refuses to replace a nonempty snapshot, and verifies exact bytes. `snapshot.json` must be a portable document (`version`, `settings`), **not** a `/api/layout` response or export of active hardware settings. Sources holding existing desktop settings can produce this document with `pc_app.portable_metadata.capture(settings)`.

```python
from pathlib import Path
from pc_app.light import layout
from pc_app.light.transport import LightSerial

snapshot = layout.parse_json(Path("snapshot.json").read_text(encoding="utf-8"), exact=True)
layout.view(snapshot)
data = layout.encode(snapshot)
wire = LightSerial()
wire.connect("REPLACE_WITH_THE_CONFIRMED_C3_SERIAL_PORT")
try:
    if wire._version().get("TARGET") != "ESP32C3_LIGHT":
        raise RuntimeError("Connected target is not C3 Light")
    if layout.read_snapshot(wire) != b"":
        raise RuntimeError("Refusing to overwrite an existing snapshot")
    layout.write_snapshot(wire, b"", data)
    if layout.read_snapshot(wire) != data:
        raise RuntimeError("Metadata did not read back byte-for-byte")
finally:
    wire.disconnect()
```

## Off-device checks

```sh
pio run -e esp32c3_light
pio run -e esp32c3_light_native_usb
LIGHT_C3_WIRE_TEST=1 PYTHONPATH=/path/to/software-checkout \
    python -m unittest discover -s test/python -p test_light_c3_wire.py -v
```

`esptool.py --chip esp32c3 image_info --version 2` verifies the boot/application header, checksum and image hash offline. The wire test runs the actual C3 entry point against the unchanged Python Light transport with host mocks; it does not prove USB enumeration, RMT waveforms, OneWire timing, LED current, or hardware wiring.

# ESP32-C6 Light — generic unprovisioned build

The browser UI and loopback server stay on the PC. The controller exposes Light serial control, binary USB RGB, optional paired LAN control/direct RGB, MQTT/Home Assistant and app OTA. Initial Wi-Fi setup and pairing use USB; after that, authenticated LAN supports lighting, metadata/profiles, host inputs, settings, GPIO/PC power and updates. Fresh NVS disables network receivers. There is no fan, pump, TACH, OneWire/DS18B20 path or firmware-hosted web UI. `DS18B20=0 SENSORS=0`, `HTEMP ENABLED=0 VALID=0` and `HTSENSOR_END COUNT=0` are compatibility responses, not measurements. Physical PC power derives from configured PWR_LED sensing and uses the guarded PWR_SW output; host presence is a separate lighting policy. See the [paired LAN contract](ESP32C6_LIGHT_LAN.md).

## Select the connector and verify the board

The generic images use the **4 MB ESP32-C6-DevKitM-1** as a compilation reference, not as an identification of the board in hand. The BIN headers specify DIO, 80 MHz, 4 MB. Check the exact board/module, flash parameters and connector wiring before considering a flash. Do not use the ESP32-C3 or ESP32-S3 BINs or the S3 updater.

| Environment | Application serial | Connector |
| --- | --- | --- |
| `esp32c6_light_native_usb` (default) | Hardware USB Serial/JTAG CDC | Native USB wired to GPIO12 (D−), GPIO13 (D+) |
| `esp32c6_light_uart` | UART0, 921600 baud | USB-to-UART bridge to GPIO16 (TX) and GPIO17 (RX) |

On fresh NVS all eight zones report `LEDS=0`; the generic images do not drive GPIO8. Use the [local USB pin configuration](ESP32C6_LIGHT_PINCFG.md) from PC Light to save exactly eight board-verified assignments, with `-1` for each unused zone. The record applies on reboot, never while saving. All C6 images reject duplicate assignments; GPIO0–3 and GPIO18–23 are common candidates. Waveshare Zero images additionally allow GPIO14, exposed on the header. These are only candidates: check the board schematic, pin exposure/usage, strip type, signal-level interface, grounding, external power/protection and pixel count before commissioning. The approximate LED current budget is not electrical protection.

The allowlist excludes both serial paths regardless of transport, all strap pins (4/5/8/9/15), pad JTAG (4–7), SPI0/1 flash (24–30), and GPIO10/11/14 for package portability on generic boards (except GPIO14 on Waveshare Zero). See Espressif's [DevKitM-1 user guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32c6/esp32-c6-devkitm-1/user_guide.html), [C6 GPIO reference](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32c6/api-reference/peripherals/gpio.html) and [external JTAG pin reference](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32c6/api-guides/jtag-debugging/configure-other-jtag.html).

### Waveshare ESP32-C6-Zero / -M: optional onboard status LED

Use `esp32c6_light_waveshare_zero_native_usb` for the onboard USB-C port (native hardware CDC). `esp32c6_light_waveshare_zero_uart` is for a separate 3.3 V UART0 adapter on TX GPIO16, RX GPIO17 and common ground; it does not expose the Light console on the onboard USB-C port. The pinned PlatformIO platform does not build with a standalone Zero manifest, so these use its C6 4 MB manifest with Arduino's `waveshare_esp32_c6_zero` pin variant. Keep GPIO8 disconnected from external circuits: it drives the onboard RGB-order WS2812 and is a boot strap sampled at reset. The indicator first drives it from application `setup()`; GPIO8 is never a configurable strip output. See [Waveshare's pinout](https://docs.waveshare.com/ESP32-C6-Zero), [RGB order FAQ](https://docs.waveshare.com/ESP32-C6-Zero/FAQ) and [4 MB FH4 schematic](https://files.waveshare.com/wiki/ESP32-C6-Zero/ESP32-C6-Zero.pdf).

**Verify the actual flash size.** The linked schematic shows the 4 MB ESP32-C6FH4; Waveshare's current product docs list the 8 MB ESP32-C6FH8. These binaries retain the existing 4 MB Light partition layout and have not been validated on an 8 MB board. PC Light v1.0.2 permits an 8 MB device only after independent verification of the existing 4 MB partition layout, boot selector and matching app identity; this is not proof of physical compatibility. Do not flash a full image or assume compatibility from the product name.

Explicit `LAN PERSIST ON|OFF` and `RGBNET PERSIST ON|OFF` store independent receiver permissions. `RXSTORE?` reports those values; legacy ON/OFF remains boot-scoped. Pair using physical USB `LANAUTH SET`. In paired mode every LAN mutation uses LANSEC; standard UDP pixels remain plaintext and require an authenticated stream claim. Key revocation durably disables both receivers before deleting the key. `CONSOLE_SYNC <16-lowercase-hex>` remains a read-only USB response boundary. See [permissions, pairing and security](ESP32C6_LIGHT_LAN.md). Native/mock coverage does not qualify physical hardware.

| LED | Meaning |
| --- | --- |
| Brief cyan | Application starting |
| Dim white | Firmware loop ready, Wi-Fi off |
| Slow amber pulse | Wi-Fi attempting connection or reconnecting |
| Blue | Wi-Fi associated with an IPv4 address |
| Green | MQTT connected over Wi-Fi |
| Purple | OTA flash writing or accepted update awaiting reboot; simply arming OTA does not change the LED |

The indicator does not report USB/host liveness. It waits until at least 150 ms into startup and the application loop is running. It uses up to 32/255 per component, sends one RGB pixel with a 320 µs low latch, retries failed transmissions at most once per second, and refreshes steady colors every five seconds. Its completion timeout is 2 ms.

On the controller's application serial console, `VERSION?` identifies this build capability with `STATUS_LED=1`. `OTA?` reports `BOARD=WAVESHARE_ESP32_C6_ZERO` and the release counter (`VERSION`); authoritative Waveshare counters are defined in `platformio.ini`. Read-only `STATUSLED?` reports `GPIO=8`, `TX=WAIT|OK|ERROR|HALTED`, `ATTEMPTS`, `OK`, `FAIL`, and the latest failure stage and numeric ESP-IDF error (retained after recovery). `TX=OK` reports driver completion and cleanup for GPIO8 only, not external strip TX or light. If the controller reports `TX=OK` but the LED stays dark, repeat the query and capture the exact responses; verifying the GPIO waveform and LED supply requires hardware access. With no application serial port, there is no such readback.

Since native USB release 7, the default ARGB DATA GPIOs for channels 1–8 are **0, 1, 2, 3, 19, 20, 21, 22**, respectively. They apply only when the saved `PINCFG` map is absent. Valid saved assignments, including all-disabled, take precedence. A malformed record or unavailable storage leaves external ARGB disabled. PC Light can still save a replacement map and apply it by rebooting. Strip counts are unchanged: the firmware uses stored settings or 30 pixels per assigned channel by default, not a measurement of the LEDs attached.

Both Waveshare builds use checked ESP-IDF RMT TX for external strips, with the same GRB bytes and power limiter. Each strip or indicator frame uses one temporary channel at 10 MHz with an explicit 320 µs low latch. A recoverable strip TX failure retries after at least 250 ms; a cleanup failure halts both TX paths until restart so neither reuses an uncertain channel. External strips start black until the last saved lighting state or a legacy manual boot effect is restored. The UART image still requires a saved pin map. The generic images do not use this backend.

`ARGBSTATE?` still returns eight `ARGBZONE` records followed by `ARGBSTATE_END`. Native CDC queues the complete reply in one write and skips the response if the TX queue cannot hold it; a transport loss can still interrupt delivery. UART keeps the same response format without the CDC queue check.

The generic `esp32c6_light_native_usb` and `esp32c6_light_uart` builds remain the LED-off option at release 3. The Waveshare updater requires the board marker, matching connector and a strictly newer release. Signed updates additionally require an already-trusted publisher; explicit paired LAN local-file updates use authenticated digest approval. v5 lacks the board marker and will not receive an automatic offer; its same-connector manual USB app-only path or publisher-signed manual LAN OTA path can bootstrap release 6. Confirm the physical board and flash size before any manual update.

Build the status-enabled images by replacing the environment names in the commands below with `esp32c6_light_waveshare_zero_native_usb` and `esp32c6_light_waveshare_zero_uart`, and add `--waveshare-zero` to the packaging command with a separate output directory.

## PC-hosted OpenRGB

`VERSION?` advertises `USB_RGB=1` on both C6 transports. With the PC Light OpenRGB bridge enabled, send its input to the PC loopback listener. The selected transport forwards frames over USB or claimed direct DDP on paired LAN. Universes 1–8 map to the corresponding logical ARGB zones; the PC reads `LEDS` and skips unassigned outputs. Only effective assignments from boot can drive external strips.

The USB frames use the [S3 RGB wire format](PROTOCOL.md#e131-bridge-and-usb-binary-rgb-frames-v3): up to 170 RGB pixels per provisioned zone, bounded by its strip length, with CRC-16/CCITT-FALSE. Only a complete CRC-valid frame can enter External mode. Incomplete input is abandoned after a gap longer than 300 ms; malformed headers and transfers exceeding 1 s are discarded until an idle gap. `OFF`/`ALLOFF` take effect immediately; stop the PC stream to prevent new frames from taking over again. Without valid refreshes the USB external frame expires after about 3 s. The default policy restores the prior native scene; disabling `RESTORE_STREAM` requests blackout. Explicit OFF remains OFF.

The PC clears its queued UDP input during connection changes and handshakes with `PING` on each open. A new handshake releases USB-owned pixels back to the native scene under the restoration policy and invalidates only USB-fed reactive/audio samples. Native USB also clears partial input and releases the same USB-owned state on a detected cable disconnect or bus reset, and requires another `PING`. Network-owned pixels keep their own [direct RGB lease](ESP32C6_LIGHT_LAN.md). UART0 has no host-port close event; it relies on the frame timeout, PC reopen delay, and the new handshake. CRC protects against corruption, not against a host intentionally resending an old packet.

## Lighting scenes, host inputs and current limit

`VERSION?` advertises `FXSAVE=1 RGBBUDGET=1 RFX=1 AUDIO=1 AUTO_FX=1`. `FX SAVE <zone> <0|1>`, `RFX SAVE <zone> <0|1>` and `AUDIOCFG SAVE <zone> <0|1>` save only that zone's selected family and explicit boot flag. They do not start or stop an effect. `FX?`, `RFX?` and `AUDIOCFG?` report `SAVED=1` when the live configuration and boot flag match the manual stored state (or factory defaults); this flag does not report the automatic snapshot. Legacy manual boot ordering follows S3: groups can override singletons, and Audio takes precedence over Reactive, which takes precedence over FX. A valid automatic snapshot then restores the last applied state, taking precedence over those manual boot flags.

`RGBBUDGET <mA>` saves the shared ARGB budget, not per-strip geometry or brightness. The allowed range is 100–20000 mA and the requested limit cannot be below the configured active strips' estimated idle draw. `ARGBSTATUS` reports the configured budget and pre-/post-limiter current estimates, not measured current.

Reactive rendering uses the S3 `RFX` grammar, but C6 accepts only host sources 25–32 with no local fallback. `RVAL <slot 1–8> <value in tenths>` accepts values through 10000000. Without a fresh sample (7 s), the device shows the amber missing-data pulse. `AUDIO <bass> <mid> <treble> <peak>` accepts four bytes and renders dark after 1.2 s without data. USB feeds require a `PING` handshake; LAN feeds require a confirmed LANSEC session. Valid USB samples have 2.5-second priority, after which stale ownership can yield to LAN. Disconnect/reset invalidates only the owning transport's samples without changing saved scenes. Neither input reaches a fan, pump or OneWire path.

## Build and verify offline

PlatformIO uses pioarduino `55.03.36` (Arduino-ESP32 `3.3.6` and ESP-IDF `5.5.2`) and Adafruit NeoPixel `1.15.2`. Use a separate `PLATFORMIO_CORE_DIR` from legacy C3/S3 builds to keep the toolchain packages isolated.

C6 builds use type-checked LTO while retaining `-Os`. Release CI requires at least 32 KiB spare in each unchanged OTA slot, measured from the actual BIN. See the [size measurements, typed NeoPixel adapter and CI budget](ESP32C6_LIGHT_SIZE_BUDGET.md).

```sh
export PLATFORMIO_CORE_DIR="$PWD/.pio/core-c6"
pio run -e esp32c6_light_native_usb -e esp32c6_light_uart
pio project metadata --json-output-path .pio/c6-project-metadata.json \
  -e esp32c6_light_native_usb -e esp32c6_light_uart >/dev/null
"$PLATFORMIO_CORE_DIR/penv/bin/python" scripts/package_c6_light.py \
  .pio/c6-project-metadata.json artifacts-network-rebuild --signed-ota-layout
(cd artifacts-network-rebuild && sha256sum -c SHA256SUMS)
```

The observed layout in both builds: bootloader `0x0000`, partitions `0x8000`, initial OTA selector `0xe000`, app0 `0x10000` and app1 `0x150000`. The packager derives offsets from PlatformIO metadata and the generated partition table. It verifies every merged component, erased gaps, the build descriptor and both app slots. A full BIN at address `0x0` would **overwrite NVS** at `0x9000`. An app BIN does not initialize a blank board. Image reports, metadata JSON and `SHA256SUMS` accompany the BINs; these development images are not publisher-signed. See the [PC-hosted USB/OTA contract](ESP32C6_LIGHT_PC_UPDATE_CONTRACT.md) for arming, signatures, version and exact image metadata.

```sh
LIGHT_C6_WIRE_TEST=1 PYTHONPATH=/path/to/pc-light-source \
  python -m unittest discover -s test/python -v
```

The wire checks use the PC Light client against a host build of the real `setup()` and `loop()` with Arduino GPIO/NVS mocks. They exercise the empty default, explicit USB pin provisioning, malformed/corrupt records, solid/effect/group operations, layout seed/readback and stale-revision rejection. With `pyserial` installed, the OpenRGB test sends loopback UDP through the real PC Light bridge and a raw PTY, then compares every rendered RGB byte on two mocked GPIOs. It also checks rejected and fragmented frames, expiry, and reconnection. The generic firmware never seeds a layout automatically. These checks do not validate USB enumeration, RMT timing, output wiring or hardware behavior. No device was accessed or flashed.

Run `python test/native/run_c6_network.py <mbedtls-include-dir>` with host mbedTLS 3.6 headers/library and Python `cryptography` to verify MQTT command filtering/discovery, real P-256 verification, and the OTA state machine over an isolated local loopback socket with mock flash. On a machine with only a versioned host library, pass `--mbedcrypto-link=-l:libmbedcrypto.so.16`.

## MQTT and Home Assistant

Provision via the local serial console or authenticated LANSEC. `MQTT BROKER <host> <1..65535>` saves DNS/IPv4 broker settings; `MQTT AUTHHEX <userHex|-> <passwordHex|->` saves optional broker credentials; `MQTT HA ON|OFF` controls discovery; `MQTT ON|OFF` explicitly activates/deactivates MQTT; `MQTT CLEAR` resets its configuration. Successful mutations report `OK MQTT_SAVED`. `MQTT CONFIG?` returns `ENABLED CONNECTED HOST_HEX PORT USER_HEX AUTH DISCOVERY TOPIC`, without the password. Wi-Fi settings and OTA commands are in the PC updater contract. USB HEX is transport encoding, not encryption; NVS is not claimed to be encrypted. LANSEC encrypts management, but the broker connection described below remains plaintext. See [richer MQTT/HA settings](ESP32C6_LIGHT_MQTT_SETTINGS.md).

MQTT 3.1.1 is plaintext TCP for a trusted LAN/broker. Set ACLs so only approved publishers can write command topics. Publish commands with QoS 0 and `retain=false`; firmware drops retained replays, duplicate/fragmented messages and stale/cross-session commands. MQTT 3.1.1 does not identify a retained command as retained when it is delivered live to an existing subscription.

`TOPIC` is `fanargb-c6-<12 lowercase station MAC hex digits>`. Under `<TOPIC>/light/<1..8>/`, command topics `set`, `rgb/set`, `brightness/set` accept `ON`/`OFF`, `R,G,B` and `0..255` respectively. Readback uses retained `state`, `rgb/state` (solid color setting, not sampled effect pixels), and `brightness/state` from the same controller used by USB. `<TOPIC>/availability` is retained `online`/`offline`, including broker LWT. HA discovery is retained at `homeassistant/light/<TOPIC>/ch<N>/config`, for provisioned lighting zones only; generic images have no light entities. To delete HA entities before changing broker or disabling MQTT, set `MQTT HA OFF` while connected and allow the retained tombstones to reach the old broker.

## Automatic restoration of the last lighting state

C6 Light saves the last applied controller-side FX, group, static/rainbow, reactive and audio configuration automatically after 500 ms without changes. USB and LAN `VERSION?` advertise `AUTO_FX=1`. An applied spatial group includes its layout (2D IDs 11–24 and configured 3D IDs 25–32), channel order, physical XY coordinates, rotations, reverse mask, gap, colors, pattern, speed, direction and brightness, including explicit per-channel brightness overrides. The ESP restores this state after restart; the [PC presence policy](ESP32C6_LIGHT_PC_PRESENCE.md) controls startup, host events, timeout and stream restoration. The default timeout is 30 seconds after first valid host contact; a configured wait-at-boot policy can gate output earlier. Returning PC traffic resumes the current scene without changing explicit OFF selections. Draft edits in the PC interface must first be applied to the controller. Animation time is not persisted, so an effect resumes with a new animation phase after restart.

Explicit OFF/STOP is remembered; stopping one member preserves the other members' geometry. Temporary USB/OpenRGB/network pixel frames, input samples and game overlays do not replace the saved scene. Reactive/audio configurations are restored but still need live host inputs. The checksum-validated automatic record (FNV-1a) is separate from manual SAVE/BOOT records; if it is valid it takes precedence on boot. Missing or corrupt automatic records fall back to existing manual boot settings. Do not remove power immediately after applying a scene; interrupted/failed NVS writes can leave the previous record. Failed writes are retried after the debounce interval. No automatic writes are made merely by booting, rendering animation frames or reapplying an unchanged scene. These behaviors are covered by native tests for both CDC and UART; physical hardware behavior has not been validated here.

Physical PC power reporting and Home Assistant power commands are documented separately in [PC power over MQTT](ESP32C6_LIGHT_PC_MQTT.md). They do not infer PC power from the lighting heartbeat.

C6 physical XYZ coordinates and strip/fan bases use a separate atomic NVS record; see [3D geometry](ESP32C6_LIGHT_SPATIAL3D.md). The group wire/persistence ABI remains compatible.

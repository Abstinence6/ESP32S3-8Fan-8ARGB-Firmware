# ESP32-C6 Light: local USB GPIO configuration

`VERSION?` advertises `PINCFG=1` only on ESP32-C6 Light. Configuration writes are local USB serial only (CDC or the USB-to-UART bridge); typed LAN supports read-only pin queries. The PC-hosted UI displays configured and effective assignments separately; saving and rebooting are explicit actions.

```
PINCFG?
PINCFG STATE=<EMPTY|VALID|INVALID|UNAVAILABLE> PENDING=<0|1> ALLOWED=0,1,2,3,18,19,20,21,22,23 CONFIGURED=<p1,...,p8> EFFECTIVE=<p1,...,p8>
```

Fields are space-separated; lists are comma-separated, in logical zone order 1–8. `-1` disables a zone; GPIO0 is not a sentinel. `STATE=EMPTY` means no saved map and no firmware default; `INVALID` means the stored record was rejected; `UNAVAILABLE` means required configuration storage could not be accessed. In these states `CONFIGURED` reports eight `-1` values and `PENDING=0`. `EFFECTIVE` is the assignment selected at boot, not wiring detection or a physical output test. Invalid or unreadable records do not activate outputs or fall back to defaults. `PENDING=1` means the valid configured map differs from the active map.

On Waveshare ESP32-C6-Zero native USB release 7, when the `map` record is absent, the firmware uses `0,1,2,3,19,20,21,22` without saving a record. To keep existing PC configuration compatible, the console reports the usable default as `STATE=VALID PENDING=0` with matching `CONFIGURED` and `EFFECTIVE` lists. An actual saved map always overrides the default, including eight `-1` values. Generic C6 and Waveshare UART builds still start with no ARGB outputs when the record is absent.

- `PINCFG SET <p1> ... <p8>` requires exactly eight decimal tokens separated by spaces, each `-1` or an allowed GPIO. A GPIO cannot appear more than once. Eight `-1` values explicitly disable all outputs. `OK PINCFG_SAVED` means the entire validated record was committed; verify via a fresh `PINCFG?`. No GPIO is switched on save. Saving is blocked while OTA is armed or in progress.
- `PINCFG REBOOT` requires a valid pending change and no armed or active OTA operation. `OK PINCFG_REBOOT` precedes the restart; reconnect to the same device and verify `PENDING=0` and `EFFECTIVE` independently. Any ordinary reboot or power cycle also loads the saved map.
- Errors begin with `ERR PINCFG`; never take an acknowledgment, lost connection or timeout as proof of application. `STRIP`, `LEDS`, `ARGBSTATE?`, USB RGB and MQTT continue to use only effective channels.

`OTA? MAP_HEX` is **immutable image compatibility** data, not the live or saved GPIO map. Do not compare `PINCFG` with image metadata or use it for OTA preflight. Application-only upgrades preserve the NVS pin record. A merged full recovery BIN overwrites NVS.

## Optional PC roles

Firmware advertising `PC_GPIO=1` supports `PINCFG FULL?`, which appends `PC_CONFIGURED=<sw,led> PC_EFFECTIVE=<sw,led> PWR_LED_LEVEL=<NA|0|1>` to the ARGB fields. Its `PENDING` covers the eight ARGB and two PC roles; `PINCFG ALL?` additionally covers the status LED. Legacy `PINCFG?` remains ARGB-only and legacy `PINCFG SET` preserves PC assignments. Both PC roles default to `-1`, including on an existing v1 ARGB record; reading it does not rewrite NVS.

`PINCFG SETROLES <p1> ... <p8> <sw> <led>` commits the complete map atomically. Duplicate/reserved pins are rejected. To move a GPIO between ARGB and either PC role, or between PC roles, first release the GPIO and reboot; then assign it and reboot again. Verify every save and reconnect using `PINCFG FULL?`. The combined v2 record is CRC-checked and fails closed on bad content. Saving both roles unassigned uses v1 again; before downgrading, do this with the new firmware and verify the reboot. Older firmware treats v2 as invalid.

- Firmware advertising `PC_PULSE=1` drives an assigned `PWR_SW` inactive LOW and accepts USB `PC PRESS` (500 ms). `PC_FORCE_MS=5000` identifies the updated five-second `PC FORCE`; older images without that field used two seconds. Updated FORCE requires a confirmed ON state from the configured PWR_LED polarity and rejects unknown/OFF. It arms the release timer before driving HIGH; a missing timer leaves the pad as an input. Pulses are blocked during a pending pin change or OTA. Typed MQTT supports state-gated ON/OFF and force commands; typed LAN has no pulse endpoint. An external isolated driver and hardware limiter must guarantee release while the ESP is resetting, unpowered or not running the app.
- `PWR_LED` reads a motherboard power indicator through a properly isolated/level-translated 0–3.3 V interface with external bias. `NA` means no applied input or an unsettled reading; a transition immediately returns to `NA`. Without explicit polarity, the legacy electrical-level filter remains HIGH after 100 ms and LOW after two seconds, and PC state remains unknown. With `PC_STATE=1`, [PCSTATE and MQTT PC power](ESP32C6_LIGHT_PC_MQTT.md) provide persisted, pin-bound polarity: the selected ON level settles after 100 ms and the OFF level after two seconds. `0`/`1` remains the electrical GPIO level. USB `PC STATUS` and typed LAN report that level; this input is separate from the onboard GPIO8 status LED.

Do not connect a motherboard header directly, inject 3.3 V into it, or assume nominal spare GPIOs are appropriate for the board. Check the board and interface schematics with power off before changing any wiring.

## Configurable controller status LED

Waveshare C6 Zero firmware advertising `STATUS_GPIO=1` provides `PINCFG ALL?`: the FULL? fields followed by STATUS_CONFIGURED, STATUS_EFFECTIVE and STATUS_ALLOWED. `PINCFG SETALL <p1> ... <p8> <sw> <led> <status>` saves all eleven roles in one CRC-checked record. The onboard addressable RGB indicator remains GPIO8 by default (including legacy v1/v2 maps); -1 disables it. GPIO8 remains a strap pin reserved from ARGB and PC roles. Other permitted GPIOs use the same RGB byte order as the onboard indicator. No pin can have two roles. Releasing and rebooting before reassigning a live non-ARGB role is mandatory. Non-default status mappings use v3; returning to the default status assignment allows the compatible v1/v2 format. Older firmware rejects v3. Legacy SET and SETROLES preserve the status role. LAN ALL? is read-only; USB is required for changes.

If required configuration storage is unavailable before defaults can be activated, all roles remain disabled. `PINCFG ALL?` then reports both status assignments as -1 and `STATUSLED?` reports `GPIO=-1 TX=DISABLED`.

# ESP32-C6 Light: local USB GPIO configuration

`VERSION?` advertises `PINCFG=1` only on ESP32-C6 Light. Configuration writes are local USB serial only (CDC or the USB-to-UART bridge); typed LAN supports read-only pin queries. The PC-hosted UI displays configured and effective assignments separately; saving and rebooting are explicit actions.

```
PINCFG?
PINCFG STATE=<EMPTY|VALID|INVALID|UNAVAILABLE> PENDING=<0|1> ALLOWED=0,1,2,3,18,19,20,21,22,23 CONFIGURED=<p1,...,p8> EFFECTIVE=<p1,...,p8>
```

Fields are space-separated; lists are comma-separated, in logical zone order 1–8. `-1` disables a zone; GPIO0 is not a sentinel. `STATE=EMPTY` means no saved map and no firmware default; `INVALID` means the stored record was rejected; `UNAVAILABLE` means required configuration storage could not be accessed. In these states `CONFIGURED` reports eight `-1` values and `PENDING=0`. `EFFECTIVE` is the assignment selected at boot, not wiring detection or a physical output test. Invalid or unreadable records do not activate outputs or fall back to defaults. `PENDING=1` means the valid configured map differs from the active map.

On Waveshare ESP32-C6-Zero native USB release 7, when the `map` record is absent, the firmware uses `0,1,2,3,19,20,21,22` without saving a record. To keep existing PC configuration compatible, the console reports the usable default as `STATE=VALID PENDING=0` with matching `CONFIGURED` and `EFFECTIVE` lists. An actual saved map always overrides the default, including eight `-1` values. Generic C6 and Waveshare UART builds still start with no ARGB outputs when the record is absent.

- `PINCFG SET <p1> ... <p8>` requires exactly eight decimal tokens separated by spaces, each `-1` or an allowed GPIO. A GPIO cannot appear more than once. Eight `-1` values explicitly disable all outputs. `OK PINCFG_SAVED` means the entire validated record was committed; verify via a fresh `PINCFG?`. No GPIO is switched on save. Saving is blocked while OTA is armed or in progress. The Waveshare Zero build additionally advertises GPIO14; other boards retain the generic list above.
- `PINCFG REBOOT` requires a valid pending change and no armed or active OTA operation. `OK PINCFG_REBOOT` precedes the restart; reconnect to the same device and verify `PENDING=0` and `EFFECTIVE` independently. Any ordinary reboot or power cycle also loads the saved map.
- Errors begin with `ERR PINCFG`; never take an acknowledgment, lost connection or timeout as proof of application. `STRIP`, `LEDS`, `ARGBSTATE?`, USB RGB and MQTT continue to use only effective channels.

`OTA? MAP_HEX` is **immutable image compatibility** data, not the live or saved GPIO map. Do not compare `PINCFG` with image metadata or use it for OTA preflight. Application-only upgrades preserve the NVS pin record. A merged full recovery BIN overwrites NVS.

## Optional PC roles

Firmware advertising `PC_GPIO=1` supports `PINCFG FULL?`, which appends `PC_CONFIGURED=<sw,led> PC_EFFECTIVE=<sw,led> PWR_LED_LEVEL=<NA|0|1>` to the ARGB fields. Its `PENDING` covers the eight ARGB and two PC roles; `PINCFG ALL?` additionally covers the status LED. Legacy `PINCFG?` remains ARGB-only and legacy `PINCFG SET` preserves PC assignments. Both PC roles default to `-1`, including on an existing v1 ARGB record; reading it does not rewrite NVS.

`PINCFG SETROLES <p1> ... <p8> <sw> <led>` commits the complete map atomically. Duplicate/reserved pins are rejected. To move a GPIO between ARGB and either PC role, or between PC roles, first release the GPIO and reboot; then assign it and reboot again. Verify every save and reconnect using `PINCFG FULL?`. The combined v2 record is CRC-checked and fails closed on bad content. Saving both roles unassigned uses v1 again; before downgrading, do this with the new firmware and verify the reboot. Older firmware treats v2 as invalid.

- The C6 Light direct-connection interface uses an active-low open-drain `PWR_SW` sink. The configured pad is an unbiased input (high impedance) while idle, including at application initialization and if timer creation/arming fails. A USB `PC PRESS` arms a 500 ms one-shot timer first, preloads LOW, then enables `OUTPUT_OPEN_DRAIN`. The release callback disables the output. `PC FORCE` holds for 5000 ms and requires confirmed ON feedback. Pending GPIO changes, OTA and overlapping pulses remain blocked. Typed MQTT supports state-gated commands; typed LAN has no pulse endpoint. The timer is not an independent hardware limiter against MCU hangs.
- `PWR_LED` uses `INPUT_PULLUP`. Connect only to a verified compatible open-drain/active-low motherboard indicator signal, not to an arbitrary LED header or power rail. `NA` means no applied input or an unsettled reading; a transition immediately returns to `NA`. With explicit `PC_STATE=1` polarity, ON settles after 100 ms and OFF after two seconds. For a verified low-side indicator driver, select `low`; other compatible 0–3.3 V logic inputs can still use `high`. An open/disconnected input reads HIGH and cannot be distinguished from OFF in active-low mode.

### Direct connection example: Waveshare ESP32-C6-Zero

Only after electrical verification, with the MCU continuously powered whenever the motherboard interface is energized and the grounds common, connect GPIO18 to PWR_SW+ (the externally pulled-up switch signal), and GPIO14 (top-side header, Waveshare-only) to the compatible active-low PWR_LED sense signal. Keep the mechanical power switch in parallel. Before connecting, verify the header pin functions, 0–3.3 V signal levels (including off, standby, sleep, startup and shutdown), sink current, and absence of unintended supply injection/back-powering. Do not connect 5 V, a floating/differential LED output, or a header not proven compatible directly; use level translation/isolation instead. A hardware interface is also required where a guaranteed release independent of the MCU is necessary. Recheck all wiring with power off.

With the factory eight-strip map and both PC roles unassigned:

```text
PINCFG FULL?
PINCFG SETROLES 0 1 2 3 19 20 21 22 18 14
PCSTATE POLARITY low
PINCFG REBOOT
PINCFG FULL?
PCSTATE?
```

Use the actual saved eight ARGB assignments if different; do not overwrite an unrelated user's map. GPIO14 is included in ALLOWED and STATUS_ALLOWED on Waveshare Zero builds; the generic C6 builds still exclude it. GPIO23 remains usable but is a rear pad. Update Windows Light to v1.0.15 or later before installing firmware with this expanded allowlist. PC roles remain opt-in and no saved pin map is overwritten by an application update. Earlier active-HIGH driver firmware is electrically incompatible with the direct connection: disconnect the motherboard wiring before installing or booting older firmware. A prior saved polarity may need changing before enabling MQTT PC control.

## Configurable controller status LED

Waveshare C6 Zero firmware advertising `STATUS_GPIO=1` provides `PINCFG ALL?`: the FULL? fields followed by STATUS_CONFIGURED, STATUS_EFFECTIVE and STATUS_ALLOWED. `PINCFG SETALL <p1> ... <p8> <sw> <led> <status>` saves all eleven roles in one CRC-checked record. The onboard addressable RGB indicator remains GPIO8 by default (including legacy v1/v2 maps); -1 disables it. GPIO8 remains a strap pin reserved from ARGB and PC roles. Other permitted GPIOs use the same RGB byte order as the onboard indicator. No pin can have two roles. Releasing and rebooting before reassigning a live non-ARGB role is mandatory. Non-default status mappings use v3; returning to the default status assignment allows the compatible v1/v2 format. Older firmware rejects v3. Legacy SET and SETROLES preserve the status role. LAN ALL? is read-only; USB is required for changes.

If required configuration storage is unavailable before defaults can be activated, all roles remain disabled. `PINCFG ALL?` then reports both status assignments as -1 and `STATUSLED?` reports `GPIO=-1 TX=DISABLED`.

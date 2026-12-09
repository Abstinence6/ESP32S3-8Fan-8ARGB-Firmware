# ESP32-C6 Light: PC-hosted web UI update contract

**Signed releases and approved local-file OTA use separate modes.** Both update actions belong to the PC-hosted web UI. The PC backend owns serial, file validation and the device HTTP request. The browser calls the PC backend only; use explicit confirmation, same-origin/CSRF protection and no credentials in GETs, logs or frontend state. There is no ESP-hosted page, browser form or CORS. Initial LAN pairing/key revocation stays on physical USB; an authenticated paired session can subsequently manage and arm updates.

## USB and maintenance commands

Existing Light serial uses newline-terminated ASCII at 921600 (`PING` → `PONG 5`). `VERSION?` reports `USB=CDC|UART NETCFG=1 OTA=1 PINCFG=1`; target remains `ESP32C6_LIGHT`. `USB_MAC` is the factory eFuse base MAC (12 lowercase hex digits, no separators), not a configured Wi-Fi MAC. `USB_ELF` is the running ESP app descriptor's ELF SHA-256 (64 lowercase hex digits, BIN bytes `0xb0` through `0xcf`), not the checksum of the BIN. An eFuse read failure omits both identity fields. `OTA?` returns:

```
OTA READY=<0|1> TRUSTED=<0|1> ARMED=<0|1> TARGET=<target> IP=<IPv4|-> PORT=8765 ACTIVE=<decimal address> MAX=<decimal bytes> MAP_HEX=<16 lowercase hex digits> VERSION=<decimal> WINDOW_MS=<decimal> SECURE=1
```

`READY` means a compatible partition pair exists. `TRUSTED` means a valid publisher public key is configured, not that OTA is listening. `OTA TRUST <130 hex digits>` installs the publisher's SEC1 uncompressed NIST P-256 public key (04 || X || Y, 32 bytes each); `OTA TRUST OFF` clears it. Both acknowledge `OK OTA_TRUST` and disarm. Use trusted physically connected serial or authenticated paired management; confirm receipt with a fresh `OTA?`. The PC operator must independently verify the public-key provenance; never TOFU from an image, and never send/store a signing private key on the PC updater or device. On the device, trust is blank by default and stored in NVS.

Waveshare ESP32-C6-Zero release 6 adds `BOARD=WAVESHARE_ESP32_C6_ZERO` to the end of this record. It appends `PUBLISHER=<130 lowercase hex digits>` only when trust is configured, reporting the already-provisioned public key. Generic builds omit both fields. Automated offers require the board and trusted publisher; a boardless legacy build can only be bootstrapped via a compatible, explicitly selected manual update.

`OTA ARM` → `OK OTA_ARMED` opens a 90-second RAM-only window, provided a key, valid slots and Wi-Fi IPv4 are active. `OTA DISARM` → `OK OTA_DISARMED` closes it immediately and aborts any upload. Window expiry, a station disconnect/IP change, trust changes or reboot cancel the window; no automatic re-arm. Require fresh `OTA?` readback, and submit immediately. One valid signed request consumes the arm for new clients; re-arm after any failed signed transfer. Use a same-subnet PC and never forward port 8765.

`ACTIVE=0` or `MAX=0` must block application-only USB updates. Recheck target, map, active slot, actual partition table and file immediately before serial writes. Initial app0 is at `0x10000`; app1 may be active after OTA. Never silently fall back to full flash. A full BIN at offset 0 overwrites NVS and is a separately confirmed recovery/initial-install artifact. Legacy USB-only C6 lacks authoritative `OTA?`; do not guess its active offset.

`WIFI CONFIG?` excludes the password. `WIFI SETHEX <ssidHex> <passwordHex|KEEP|->` → `OK WIFI_SET` saves and enables station mode; `KEEP` only for configured SSID, `-` explicitly selects open Wi-Fi. `WIFI OFF` → `OK WIFI_OFF` clears and disables it.

Waveshare native USB r9 adds `LOCAL=1`. The physical console accepts `OTA ARMLOCAL <PC IPv4 as eight hex digits in network order> <decimal image length> <64 hex SHA-256 digits>` → `OK OTA_LOCAL_ARMED`, without publisher trust. Only the station's subnet is allowed, and the listener remains bound to the station IPv4. `OTA?` reports `ARM_MODE=LOCAL` while the 45-second RAM-only window is open. Disarm, expiry, a CDC reset/unplug (as detected by firmware), a station disconnect/IP change, trust changes or reboot revoke it. The signed `OTA ARM` command and its trust requirement are unchanged. Generic and UART builds do not support the local arm.

## Paired LAN local-file approval

After physical USB pairing, the PC may hold an authenticated LANSEC connection and send `OTA ARMSEC <exact decimal BIN length> <64 hex SHA-256 digits>`. `OK OTA_SECURE_ARMED` acknowledges a 45-second, single-transfer local approval bound to that connection and its actual peer IPv4. A fresh authenticated `OTA?` must report `SECURE=1 ARM_MODE=SECURE`, the expected identity, current/maximum slot and window. This is local administration authorized by the pairing key; it is not a publisher signature.

The PC keeps the secure control connection through the `/ota/local` upload response. Existing source, exact length/hash, target/connector, board/map, increasing release, valid image and inactive-slot checks remain. Disconnect, key rotation/revoke, link loss or explicit disarm before acceptance revokes the window and aborts writing. After `UPDATE_ACCEPTED`, closing the control socket does not cancel the pending reboot. USB disconnection alone does not revoke a separately owned secure LAN window.

Take exclusive transport/maintenance ownership before arming. A lost arm ACK does not authorize an upload retry. A missing upload response leaves the result unconfirmed. Reconnect through a new authenticated session and verify the same physical identity, board/connector/map, intended inactive slot, new release and exact ELF hash. Never replay ARM/upload automatically or downgrade a failed publisher-signature update to local approval. The complete framing/cryptographic contract is in [paired LAN control](ESP32C6_LIGHT_LAN.md).

## Device HTTP (PC backend to local IPv4, only when armed)

`POST /ota/upload HTTP/1.1` on TCP 8765 is the only route in the signed window. Send the exact raw app BIN body, one `Content-Length` and one `X-OTA-SHA256` (64 hex digits), plus one `X-OTA-Signature` (128 hex digits: unsigned big-endian raw ECDSA `r || s`, each padded to 32 bytes). Sign **SHA-256 of the exact raw BIN**, using P-256 ECDSA with SHA-256 (provide BIN bytes to a normal signing API or the 32-byte digest to a prehashed API, not a double hash). This is a publisher signature on the artifact, **not client authentication**. Verify publisher signature and input image locally before arming. No Expect, transfer encoding, content encoding, multipart or redirect. No status/challenge GET. Use pre-signed artifacts; never generate a signing key on device or in the updater.

The device verifies the publisher signature before beginning flash, accepts only the correct C6 Light variant and immutable image map tag with a strictly newer version than the running app, and checks exact length (1024 through inactive slot capacity), streamed digest and ESP image validity before selecting the inactive slot. HTTP 200 + `UPDATE_ACCEPTED` indicates boot selection only; reconnect and read serial or the authenticated LAN session after reboot. Builds advertising `BOOT_HEALTH=1` also require the health confirmation described below. A missing response is unconfirmed, not grounds to auto-retry. There is no remote arbitrary-rollback command. This is an application-level policy, not secure boot, eFuse anti-rollback, TLS confidentiality, or LAN DoS protection; any LAN peer can submit a correctly publisher-signed future image during the window.

In a **local** window only `POST /ota/local HTTP/1.1` is admitted; signature headers and browser `Origin` are rejected. The accepted TCP source must exactly match the PC address supplied on USB or bound to the authenticated ARMSEC connection. The request must have the length and SHA-256 approved over USB or LANSEC, and the complete streamed app must match that digest. The one admitted transfer still needs the same board, connector, map, version, image and inactive-slot checks. The window is not an always-on service and grants no authority to upload different bytes. It is not TLS/secure boot or protection against denial of service. Use only a trusted local network and trusted manually selected app.

## Post-boot health and rollback

`VERSION?` and authenticated LAN capabilities advertise `BOOT_HEALTH=1` when
`BOOTHEALTH?` is available. It is a read-only query on the physical console and
paired management connection; it does not confirm an image or change its state.

```text
BOOTHEALTH VERSION=1 STATE=HEALTHY REASON=NONE RELEASE=23 ELF=<64 lowercase hex digits> ACTIVE=65536 ROLLBACK=1 PENDING=0 UPTIME_MS=4200
```

`STATE` is `CHECKING`, `HEALTHY`, or `FAILED`. `REASON` is `STARTUP` until setup
finishes, `SETTLING` while completed-loop checks run, and `NONE` only when
healthy. Failure reasons are `LOCAL_INIT`, `PARTITIONS`, `OTA_STATE`, `IDENTITY`,
`WATCHDOG`, `TIMEOUT`, `CONFIRM`, or `ROLLBACK_DISABLED`. `ELF` has the same
meaning as `USB_ELF`; `ACTIVE` is the running application partition address.
`UPTIME_MS` is the current unsigned 32-bit boot uptime and may wrap.

The PC must bind the reply to the same physical controller and require the
expected release, exact ELF hash, intended application slot, `STATE=HEALTHY`,
`REASON=NONE`, and `PENDING=0` before claiming post-boot health confirmation.
`CHECKING` is a bounded read-only wait, never an upload retry. Seeing an older
image after reboot is not successful installation of the requested image.
An older build without the capability can be identified by existing readback,
but cannot provide this self-check confirmation.

After USB-controlled OTA, the PC leaves the serial handle closed for 18 seconds
before reopening it. Opening a UART adapter can toggle DTR and reset a pending
application; waiting inside an already-open serial handle would be too late.
This grace covers the 15-second startup deadline and delayed reboot. The normal
reconnect timeout starts after that grace. Paired-LAN reconnects do not toggle
serial control lines and can poll health after the short reboot delay.

The pinned Arduino-ESP32 3.3.6 / ESP-IDF 5.5.2 C6 SDK enables bootloader
application rollback. Arduino's default early acceptance is deferred through
its `verifyRollbackLater()` hook. C6 initialization records local storage and
subsystem readiness; an empty GPIO map, absent PC, disconnected Wi-Fi, or
unavailable MQTT broker does not itself fail the check. The application must
finish setup and at least four normal main-loop iterations, with at least two
seconds elapsed from setup entry. For a pending image it then calls
`esp_ota_mark_app_valid_cancel_rollback()` and reads back `ESP_OTA_IMG_VALID`.
It never reports healthy merely because an upload was accepted or a connection
was established. Further OTA arming is blocked while checking or failed;
`OTA? READY` retains its existing partition-layout meaning.

`PENDING=1` means the running image still awaits bootloader verification.
`ROLLBACK=1` means a usable previous image was checked at this boot using
`esp_ota_check_rollback_is_possible()` with rollback support enabled. It is
cleared before a subsequent OTA operation may erase that slot. A first serial
installation or a missing/invalid previous image can correctly report
`ROLLBACK=0`; local self-check success can still produce `HEALTHY`.

For a pending image with a valid fallback, a startup-only independent timer
restarts the device if setup or the normal loop fails to reach confirmation
within 15 seconds. The bootloader rejects the still-pending image on that boot.
An explicit initialization or confirmation failure asks ESP-IDF to invalidate
the pending image and roll back. Failure handling re-reads the current state
and never invalidates an already-valid image. If no valid fallback exists, or
the rollback API fails, it reports failure without creating an automatic reboot
loop. A crash, reset or power loss before confirmation follows the installed
bootloader's rollback policy. Application-only updates do not replace an old or
custom bootloader, so rollback is conditional on that installed bootloader and
the previous image; the status is not a blanket recovery guarantee.

All production C6 profiles wrap Arduino's early `nvs_flash_init()`: the two
SDK errors that would otherwise trigger automatic NVS erasure are passed to
Arduino as `ESP_FAIL`. Existing namespaces remain intact for failure reporting
and rollback; a fresh empty partition still initializes normally. This applies
to generic and Waveshare, CDC and UART, before the application self-check starts.

This check does not migrate or erase persistent configuration and does not
verify optical output, attached peripherals, network reachability or a physical
hardware soak test. Native tests cover pending/first-install states, failed
initialization, confirmation failures, no fallback, the startup timer, millis
rollover and identity readback. Physical power interruption/rollback acceptance
remains a separate board test.

References: [ESP-IDF 5.5.2 OTA rollback](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32c6/api-reference/system/ota.html)
and the pinned Arduino `cores/esp32/esp32-hal-misc.c` startup hooks.

## Image identity

Exact targets: `FANARGB-OTA-V1:ESP32C6-LIGHT-CDC` and `FANARGB-OTA-V1:ESP32C6-LIGHT-UART`. App magic `0xe9` at offset 0, little-endian chip ID `13` at `0x0c`, ESP app descriptor magic `0xabcd5432` at `0x20`. At `0x120`, 40-byte ASCII target (NUL-terminated, zero padded); at `0x148`, the 8-byte immutable legacy image map tag; at `0x150`, unsigned little-endian 32-bit release counter. The tag is `ffffffffffffffff` in these builds and is reported in `OTA? MAP_HEX` and package `map_hex`. The [configured and effective GPIO maps](ESP32C6_LIGHT_PINCFG.md) are separate runtime state: never substitute a saved map or a firmware default for the tag during preflight. The app-only update does not write NVS; a full recovery image does overwrite NVS. `FANARGB_LIGHT_OTA_VERSION` defaults to 3 for generic builds; use current Waveshare counters in `platformio.ini` and authoritative `OTA?` readback; increase it strictly for each releasable upgrade. Reference flash: two `0x140000`-byte slots at `0x10000` and `0x150000`. Only app BINs are OTA inputs. For the signed mode, development artifacts are ineligible unless explicitly signed by the publisher; their checksums do not replace a signature. For local mode, USB or authenticated LANSEC authorizes the matching app digest and expected peer.

Waveshare release 6 adds the exact ASCII `FANARGB-WS-C6-ZERO-V1` at `0x154`, zero padded to 24 bytes within the first image segment. It leaves the legacy fields unchanged. Waveshare release 6 requires this marker on future signed LAN updates, in addition to the existing target, map and counter checks. Generic builds retain their legacy descriptor and OTA checks.

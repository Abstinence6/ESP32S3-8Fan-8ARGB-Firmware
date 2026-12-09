# C6 Light: paired LAN control and direct RGB

The UI and HTTP API run on the PC. The ESP provides a bounded typed TCP control
service, optional UDP pixels and a separately armed OTA HTTP receiver.
Fresh storage leaves both control and pixel receivers disabled. Configure Wi-Fi,
confirm the physical device and provision the initial pairing over USB. An
already paired and network-provisioned controller supports subsequent LAN-only
lighting, settings, profiles, GPIO, PC power and app updates.

## Receiver permissions and pairing

The independent commands are `LAN ON|OFF`, `RGBNET ON|OFF`
(boot-scoped) and `LAN PERSIST ON|OFF`, `RGBNET PERSIST ON|OFF`
(persisted). `RXSTORE?` reports stored permissions; `LAN?` and
`RGBNET?` report runtime/listener state. Once paired, these commands are also
available inside authenticated LANSEC. Enabling one receiver does not enable the
other. Wi-Fi loss closes listeners and releases current ownership; reconnect
reopens only receivers whose permissions remain enabled.

Initial key creation, rotation and revocation are USB-only:

```text
LANAUTH SET <64 lowercase hexadecimal digits: 32-byte key, not all zero>
OK LANAUTH KEY_ID=<16 lowercase hex digits>

LANAUTH?
LANAUTH V=1 PAIRED=<0|1> KEY_ID=<-|16 lowercase hex digits>

LANAUTH CLEAR
OK LANAUTH_CLEARED
```

The key fingerprint is the first eight bytes of SHA-256(key), encoded as hex.
The key is stored in a separate versioned, CRC-checked NVS record. Failed writes
keep the previous key. A damaged or unreadable record remains logically paired
but unusable, so corruption cannot silently enable unauthenticated control.
Recover through physical USB SET/CLEAR. NVS and USB HEX encoding are not claimed
to encrypt stored or physical-console credentials.

The shipping USB CLEAR route first stops/relinquishes active sessions and
persists **both** receiver permissions OFF. Only successful writes/readback allow
the key to be deleted. The two existing receiver keys are separate NVS records:
a partial failure returns `ERR LANAUTH receiver NVS`, retains the pairing
key, and leaves any successful OFF write in place. A later key-write failure
also leaves receivers disabled. After successful revocation, returning to the
basic unpaired service requires a later explicit USB receiver enable.

Pair rotation revokes existing secure sessions and stream ownership. Remote
commands cannot create, rotate, read or clear the shared pairing key.

## Transport and compatibility

TCP 8766 retains the `FANARGB-LAN-2\n` greeting and records:

| Field | Encoding |
| --- | --- |
| Payload length | Two-byte unsigned big-endian, 1–2048 |
| Record sequence | Four-byte unsigned big-endian, starts at 1, exact next value |
| Payload | Exactly the declared bytes |

There is one control connection. The greeting timeout is 5 seconds and normal
idle timeout is 20 seconds. An armed OTA session allows 60 seconds of control
idle time; the OTA receiver's own 45/90-second admission window still applies.
Sequence errors, oversized frames and invalid secure messages close the socket.

Public `VERSION?` retains the OTA target
`FANARGB-OTA-V1:ESP32C6-LIGHT-CDC|UART`, `DEVICE_ID`,
`LAN_API=2` and `RELEASE`. New capabilities include
`LAN_AUTH=1 LAN_PAIRED=0|1 LAN_MAX=2048 LAN_MGMT=1`.
The authenticated VERSION reply uses the full serial-compatible
`TARGET=ESP32C6_LIGHT USB=CDC|UART USB_MAC=... USB_ELF=...` shape.
Existing clients can retain their 1024-byte frame limit for the basic contract.

An explicitly enabled, unpaired controller retains the previous basic typed
lighting protocol. Once paired, **all LAN mutations**, including PC heartbeat,
require LANSEC. Public diagnostics remain limited; public Wi-Fi readback omits
SSID/credentials and public PC status has no power actuation. New configuration,
metadata, host feeds, physical PC commands and OTA management always require
pairing. The dispatcher does not forward arbitrary commands to the USB console.

Receivers bind to station IPv4 and accept same-subnet RFC1918 peers.
mDNS advertises API 2, device ID/target and control port, with web/OTA ports zero.
The ID, address restrictions and public discovery are not authentication.
The client must match its saved identity and verify the authenticated session;
a public identity response alone cannot prove ownership of a key.

## LANSEC v1 byte contract

1. The client creates a fresh random 16-byte nonce for each connection.
2. It sends `LANSEC BEGIN <32 lowercase client nonce hex digits>\n`.
3. The device generates its own fresh random 16-byte nonce and replies:

```text
LANSEC READY V=1 DEVICE_ID=<12 hex> KEY_ID=<16 hex> CLIENT=<32 hex> DEVICE=<32 hex>\r\n
```

HKDF-SHA256 derives two 32-byte AES keys. IKM is the paired key. Salt is
`client_nonce_bytes || device_nonce_bytes`. Info is exact ASCII
`FANARGB-LAN-SEC-1|<device_id>|C2D` for requests and
`FANARGB-LAN-SEC-1|<device_id>|D2C` for replies.
Both nonces participate; a malicious peer cannot force key/IV reuse merely by
repeating its own nonce against a client that creates a fresh nonce.

AES-256-GCM uses a 12-byte IV: the first eight device nonce bytes followed by
the four-byte big-endian counter. Counters start at 1 and advance exactly once
per request/reply; they never wrap or resume after reconnect. Directional keys
are different. The exact ASCII AAD is:

```text
FANARGB-LAN-SEC-1|<device_id>|<client_nonce_hex>|<device_nonce_hex>|C2D|<counter>
FANARGB-LAN-SEC-1|<device_id>|<client_nonce_hex>|<device_nonce_hex>|D2C|<counter>
```

The encrypted envelope, itself an outer record payload, is:

```text
LANSEC <canonical decimal counter> <standard Base64(ciphertext || 16-byte tag)>\n
```

Plaintext requests are 1–768 printable ASCII bytes, **without** a line ending.
Plaintext replies are at most 1408 bytes, including terminal CRLF; multiline
readbacks are permitted. Only bounded complete requests reach typed handlers.
The first encrypted request must be `LANSEC CONFIRM` and its authenticated
reply is `OK LANSEC\r\n`. No mutation can precede confirmation.
After BEGIN, plaintext commands are rejected. Bad tags, wrong/repeated counters,
old-session ciphertext, control bytes and oversized messages close the socket.
There is no automatic replay of a mutation after a lost reply.

Cryptographic references: [HKDF, RFC 5869](https://www.rfc-editor.org/rfc/rfc5869.html)
and the [official mbedTLS GCM API](https://mbed-tls.readthedocs.io/projects/api/en/v3.6.7/api/file/gcm_8h/).

## Authenticated typed commands

The ordinary lighting records and their readbacks remain compatible. Every
mutation is validated before applying it; OTA/reboot and pending GPIO guards
remain in force.

| Area | Commands and behavior |
| --- | --- |
| Native lighting | LED/ALLLED/OFF/ALLOFF/RAINBOW, BRIGHT, FX/FX?, FXGROUP/FXGROUP?, STRIP/STRIPCFG?, REVERSE, FANLED/FANLED?, IDENTIFY, LEDCAL, ARGBSTATE?, ARGBSTATUS |
| Profiles and layouts | Existing typed scene/group operations plus META?/META BEGIN/CHUNK/COMMIT/READ/CANCEL. LAN staging has its own owner and is cancelled on disconnect. |
| Reactive/audio | RFX/RFX?, RVAL, AUDIOCFG/AUDIOCFG?, AUDIO and RGBBUDGET use the same bounded handlers/readback as USB. Valid USB-fed inputs have 2.5-second priority; stale ownership can yield to LAN. Disconnect invalidates only that transport's live inputs. |
| Presence | PCPOLICY?; PCPOLICY SET enabled timeout_ms wait_at_boot host_events restore_stream; PCHOST? and PCHOST UNKNOWN/AWAKE/SUSPEND/SESSION_END; PCHEARTBEAT/PCPRESENCE? |
| Physical XYZ | SPATIAL3D? returns a header, eight channel records and SPATIAL3D_END. SPATIAL3D BOX/SET remains compatible. With SPATIAL3D_TX=1, SNAPSHOT returns version 2 and a revision token; APPLY validates and saves the entire eight-channel XYZ record once. SNAPSHOT is read-only during maintenance. See [spatial geometry](ESP32C6_LIGHT_SPATIAL3D.md). |
| GPIO and PC sensing | PINCFG?/FULL?/ALL?, typed PINCFG changes/reboot, PCSTATE?/PCSTATE. Pending changes still need explicit reboot and fresh readback. |
| Network | WIFI/MQTT settings and diagnostics; LAN/RGBNET receiver permissions; RXSTORE?. Secret values are not returned by configuration readback. |
| Physical PC power | PC ON/OFF/FORCE; PRESS resolves from fresh PWR_LED state. Unknown/unavailable state is refused. Started pulses return OK PC_PULSE; an already-satisfied desired state returns OK PC_NO_CHANGE. Pulse timers, busy guards and duplicate-action latches remain shared with MQTT. |
| OTA | BOOTHEALTH? reports startup verification bound to the running image; OTA?, publisher trust/signed ARM/DISARM, and authenticated ARMSEC are described below. ARMLOCAL is explicitly USB-only. |

Policy timeout is 5000–600000 ms in 1000 ms steps. Defaults remain enabled,
30000 ms, standalone startup, host events enabled, native stream restoration.
Host state describes PC-side observation; it does not infer the physical
PWR_LED-derived power state. See [presence](ESP32C6_LIGHT_PC_PRESENCE.md) and
[PC power](ESP32C6_LIGHT_PC_MQTT.md).

## Direct RGB ownership

RGBNET enables standard unicast E1.31/5568 or DDP/4048 reception. DDP uses RGB
type 1, destination 1–8, zero offset and one complete packet. E1.31 universes
1–8 map to physical channels; multicast/preview/terminated/synchronized streams
are not supported.

In paired mode, an authenticated control connection first obtains a channel mask:

```text
RGBSTREAM CLAIM <1..255 mask>   -> OK RGBSTREAM
RGBSTREAM RELEASE <mask>       -> OK RGBSTREAM
RGBSTREAM?                    -> RGBSTREAM MASK=<own mask> OWNED=<0|1>
```

Claims belong to the current connection and peer IP. Unclaimed pixels or packets
from a different IP are rejected. USB pixels take priority and revoke affected
claims. Disconnect, key rotation, receiver shutdown and network loss release
ownership. A native lighting command may replace its own claimed stream, but
cannot overwrite a foreign/USB stream; failed commands do not relinquish claims.

The existing 2.5-second per-channel packet lease checks protocol/source and
E1.31 CID, with protocol sequence handling. Loss/release restores the previous
native lighting by default; disabling RESTORE_STREAM requests blackout instead.
Explicit OFF selections remain OFF. Current budget and strip length always apply.

**UDP pixels remain plaintext and are not cryptographically authenticated.**
LANSEC protects management and lease creation. The lease/source filter does not
provide GCM protection against spoofed pixel packets or LAN denial of service.
Use the explicitly enabled pixel receiver only on a trusted private network.

## LAN-only OTA after pairing

Inside LANSEC:

```text
OTA ARMSEC <decimal exact BIN size> <64 hex SHA-256 digits>
OK OTA_SECURE_ARMED
```

This is an authenticated local approval for an explicitly selected app, distinct
from a publisher signature. The current control connection and its actual peer
address own a 45-second, single-transfer window. OTA? reports SECURE=1 and
ARM_MODE=SECURE while armed. Keep the secure socket through the HTTP response.
The PC submits exact approved bytes to POST /ota/local on TCP 8765; the existing
size/hash, source, board/target/map, increasing counter, inactive-slot and ESP
image checks remain. Disconnection/revocation before acceptance aborts the
window/upload. After UPDATE_ACCEPTED, closing the control connection must not
cancel the pending reboot.

Signed ARM and POST /ota/upload remain separate and require the configured
publisher key. There is no silent downgrade from a failed signature check.
A lost ACK is unconfirmed and cannot trigger an automatic mutation/upload retry.
After reboot, create a fresh authenticated connection and verify identity,
connector, board/map, expected inactive slot, release and ELF fingerprint.
See the complete [update contract](ESP32C6_LIGHT_PC_UPDATE_CONTRACT.md).

## Validation scope

Native tests compile the production transport, crypto, typed service and RGB
ownership against GPIO/NVS mocks, use real loopback TCP/UDP and independent
Python AES-GCM/HKDF, and optionally run the actual desktop C6Wire/LanDevice.
The OTA runner uses the production HTTP state machine with mocked flash and
real host mbedTLS/P-256. These checks do not validate radio delivery, USB
enumeration, physical pulses, RMT timing or real flash/reboot behavior.

```sh
LIGHT_MBEDTLS_INCLUDE=/path/to/mbedtls-3.6.6/include \
LIGHT_C6_PC_SOURCE=/path/to/software PYTHONPATH=test/python \
python -m unittest test_light_c6_lan_secure -v
python test/native/run_c6_network.py /path/to/mbedtls-3.6.6/include \
  --mbedcrypto-link=-l:libmbedcrypto.so.16
```

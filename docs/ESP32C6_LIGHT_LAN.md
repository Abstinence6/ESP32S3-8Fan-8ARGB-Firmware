# C6 Light: trusted LAN and direct RGB

Both receivers are off at boot and independent of one another. With Wi-Fi already configured over USB, either confirm each receiver in Light’s LAN panel or send `LAN ON` or `RGBNET ON` over USB to enable that receiver for this boot. USB `VERSION?` advertises `NET_RX=1` for PC setup; `LAN?`/`RGBNET?` use separate readback, so permission is not a promise of an open listener or received frames. `LAN?`, `RGBNET?`, `LAN OFF`, and `RGBNET OFF` are also USB-only. Changing Wi-Fi settings revokes both opt-ins. A lost station link closes sockets and releases direct RGB; a reconnect can reopen listeners if still enabled. PINCFG reboot and an armed OTA window suspend these services. None of these commands authorizes OTA.

**Use only on a trusted, isolated LAN.** The receiver sockets bind to the station IPv4 address and accept only peers on the same RFC1918 subnet. Do not forward the ports. This is reachability filtering, not authentication or encryption. The public handshake, record sequence, controller ID and mDNS are not security credentials.

## Typed LAN control (TCP 8766)

C6 uses the Main transport's `FANARGB-LAN-2\n` greeting and big-endian length/sequence records (one client, 1–1024 byte records, 20 s idle timeout). A discovery candidate from `_fanargb._tcp` must match the ID/target in `VERSION?` and the ID/IP in `WIFI CONFIG?`. Main needs the C6 LAN identity allowlist change for discovery and identity-based reconnect. The C6 target is not added to Main's legacy OTA allowlist. No web or OTA port is advertised. Manual-IP connections do not authenticate identity.

The basic records are `PING`, `VERSION?`, `WIFI CONFIG?` (or `WIFI STATUS`), `LEDS`, `ARGBSTATE?`, `PC STATUS`, `LED <ch> <r> <g> <b>`, `ALLLED <r> <g> <b>`, `OFF <ch>`, `ALLOFF`, and `RAINBOW <ch>`. The optional `LIGHT_CTL=1` capability adds the forms below. `VERSION? RELEASE` is the build's existing OTA release counter, not the console protocol version and not update eligibility.

| Area | Allowed LAN records | Effect |
| --- | --- | --- |
| PC presence (`PC_HEARTBEAT=1`) | `PCHEARTBEAT`; `PCPRESENCE?` | A heartbeat renews the 30-second lighting gate; readback does not. See [PC presence](ESP32C6_LIGHT_PC_PRESENCE.md). |
| Single strip | `BRIGHT <ch> <byte>`; `FX? <ch>`; `FX SET <ch> …`; `FX SAVE <ch> <0 or 1>` | Brightness or an explicit one-strip save persists; apply is live. No unscoped save. |
| Spatial groups | `FXGROUP? <slot>`; `FXGROUP SET <slot> …`; `FXGROUP START/STOP <slot>`; `FXGROUP SAVE <slot> <0 or 1>` | The same order, angles and XY as USB; explicit save alone changes boot settings. |
| Fan LED partitions (`FAN_GEOMETRY=1`) | `FANLED? <ch>`; `FANLED <ch> <ring> <hub>` | Persistent outer/hub counts for spatial sampling; sum must match the current strip count. See [fan geometry](ESP32C6_LIGHT_FAN_GEOMETRY.md). |
| Outputs and maintenance | `PINCFG FULL?`; `STRIPCFG? <ch>`; `STRIP <ch> <1–170>`; `REVERSE <ch> <0 or 1>`; `ARGBSTATUS`; `IDENTIFY <ch>`; `LEDCAL <ch> <0 or 1>` | GPIO map and current estimates are read-only; count/reversal are scoped and persistent. Identify/calibration are temporary acceptance, not optical readback. |

All records are parsed into a fixed set of typed requests; bytes are never passed to the USB console. The application lines are capped at 192 bytes, count/angle/layout bounds apply, and group membership is validated before mutation. Output mutations are refused when a targeted strip is externally streamed; unrelated strips are not blocked. A count/reversal write is refused while a pin map awaits USB restart. USB remains independently available. There is no raw console, LAN binary RGB, Wi-Fi/MQTT credentials or configuration, portable metadata mutation, pin assignment/reboot, power actuation, cooling, OTA query, arm, or upload via this TCP dispatcher. C6 signed and local OTA remain governed by their existing separate USB approval and OTA service contracts.

## Direct RGB (UDP)

- Unicast E1.31 on port 5568: universes 1–8 map to ARGB 1–8. Standard RGB DMX payloads are accepted; preview, terminated and synchronized streams and multicast are not supported.
- Unicast DDP on port 4048: Main-compatible RGB type 1, destination 1–8, zero offset, one complete packet. No splitting, request/reply, or timestamps.
- Each channel is held by the first valid source (protocol and IPv4; E1.31 also uses CID) for 2.5 s from the last accepted frame. An invalid, duplicate or competing frame does not refresh the lease. An accepted frame supersedes an identification/calibration overlay on that output. Loss/expiry turns the network-owned channel off; it does not restore the previous scene. A valid USB pixel frame can take over; direct RGB waits while USB owns that external stream. A USB `PING` or CDC reset clears only USB-owned pixels. The existing strip geometry limits and current budget still apply.

## PC power

`PC STATUS` remains read-only and reports an electrical level or `NA`. The LAN dispatcher does not configure PC polarity or actuate the power switch. USB configuration and MQTT power controls have their own [PC power contract](ESP32C6_LIGHT_PC_MQTT.md); physical power state is independent of the lighting heartbeat.

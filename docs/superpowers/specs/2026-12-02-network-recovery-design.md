# Network recovery and desktop discovery

Approved scope: firmware items 1 and 2, plus the minimal readback/discovery contract needed by selected Software items 3 and 7. Firmware release automation is implemented separately.

## Ownership

The Arduino loop remains the sole owner of fan, lighting, PC-power, profile and persistent settings changes. A dedicated low-priority MQTT task owns every PubSubClient/WiFiClient operation, including disconnect, DNS, connect, subscribe, publish and loop. Fixed-capacity single-producer/single-consumer mailboxes carry copied configuration, outgoing retained publications and incoming commands. Producers never wait. Configuration generations invalidate queued work immediately; commands also expire. OTA suspension changes the generation before the normal control loop returns.

Main-loop formatting of status/discovery reads controller state without concurrent mutation. Queue pressure delays discovery retries and skips replaceable periodic status; it cannot delay cooling. The MQTT task never dereferences controllers or Preferences. A blocked socket can delay MQTT alone.

## Wi-Fi

A portable, event-driven recovery policy has DISABLED, CONNECTING, WAIT_IP, CONNECTED and BACKOFF states. Arduino automatic reconnect is disabled. Arduino 2.0.17 still performs one unconditional first-disconnect retry; entering BACKOFF explicitly cancels it once, while subsequent intentional disconnect events cannot trigger a cancellation loop. Link readback checks STA_HAS_IP_BIT as well as WL_CONNECTED because AUTH_EXPIRE can leave the latter cached. Association and DHCP have separate deadlines, failed attempts use bounded exponential backoff, and retry history resets only after a stable connection. Credential changes stop existing UDP receivers and cancel the old attempt before reconnecting. Identical credentials and KEEP on an in-flight/connected attempt remain no-ops. UDP startup is all-or-nothing and retried with a delay.

Wi-Fi event callbacks only copy event data; the main loop changes recovery state. A status fallback recovers if events are lost. No speculative transmit-power or sleep-policy change is included.

## Backward-compatible desktop contract

`WIFI CONFIG?` retains ENABLED, CONNECTED, SSID_HEX, PASSWORD_SET and IP. It appends STATE, RSSI (0 unavailable), CHANNEL (0 unavailable), REASON (last numeric disconnect reason, 0 none), DROPS, ATTEMPTS, UPTIME_MS, RESET (ESP reset-reason number), and DEVICE_ID (12 lowercase hexadecimal characters from efuse identity). VERSION also returns DEVICE_ID and the full OTA TARGET for LAN-capable builds. No credential is included.

When LAN control is actually listening, mDNS advertises `_fanargb._tcp.local.` at port 8766 with hostname `fanargb-<id>` and TXT id, api=2, target, version, web_port and ota_port. Target comes from the same marker as OTA image validation. Optional unavailable services have port 0. Loss of Wi-Fi, LAN disable and OTA suspension withdraw the advertisement. Desktop still verifies identity and protocol over LAN; mDNS is discovery, not authentication.

## Validation and limits

Native behavioral tests cover time wrap, association/DHCP deadlines, repeated disconnects, backoff reset, queue pressure, stale-generation rejection, expired commands and a deliberately stalled worker while the main side continues. The existing controller safety suite and both R2/LC25 ESP32 builds remain required. Device/RF/router soak tests require hardware and are reported separately from code verification.


## Pinned upstream behavior

- Arduino-ESP32 2.0.17 [WiFiGeneric.cpp](https://github.com/espressif/arduino-esp32/blob/2.0.17/libraries/WiFi/src/WiFiGeneric.cpp) dispatches its first unconditional reconnect before user event callbacks; AUTH_EXPIRE clears connection/IP status bits without necessarily changing the cached WL_CONNECTED enum. The adapter regression reproduces both cases.
- [WiFiGeneric.h](https://github.com/espressif/arduino-esp32/blob/2.0.17/libraries/WiFi/src/WiFiGeneric.h) exposes getStatusBits/STA_HAS_IP_BIT; no private driver state or new framework version is required.
- [ESPmDNS.h](https://github.com/espressif/arduino-esp32/blob/2.0.17/libraries/ESPmDNS/src/ESPmDNS.h) exposes the bundled mdns API. Service creation and TXT updates check esp_err_t results and retry initialization failures with a bounded delay.

# Network recovery implementation

- [x] Add and test fixed-capacity MQTT mailbox/worker boundary, including blocked transport and generation cancellation.
- [x] Integrate all MQTT operations through the worker; retain main-thread command/controller/NVS ownership and OTA exclusivity.
- [x] Add and test explicit Wi-Fi recovery policy; integrate events, deadlines and receiver lifecycle.
- [x] Add backward-compatible diagnostic fields and stable identity.
- [x] Advertise actual LAN availability with mDNS and shared OTA target identity.
- [x] Isolate blocking mDNS SDK administration in its own worker; test stalled-advertiser revocation.
- [x] Run host safety tests and compile R2 plus locked LC25 targets; document evidence and physical validation limits.

## Verification, 2026-12-02

[CI run 46869608021](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Firmware/actions/runs/46869608021)
passed the full native suite and both real ESP32-S3 builds for branch commit
`7afab5c9d6af7a6f2946fe68f6371d4df039f2bc`. Local builds of the same commit also
passed. Both targets used 152872 bytes of static RAM (46.7%); this build-time
figure is not a runtime task stack or heap margin measurement.

Targeted native tests exercise an actually stalled MQTT transport while the
main thread continues, configuration revocation and stale-command expiry,
retained discovery delivery, association/DHCP deadlines, backoff and rollover,
partial UDP bind recovery, and a stalled mDNS advertiser whose eligibility is
revoked without blocking the control loop. The UDP test compiles the production
ESP32 source path against narrow transport mocks.

The actual Arduino 2.0.17/ESP-IDF implementation was reviewed for SDK reconnect
and mDNS blocking behavior. These checks cannot establish behavior at a specific
router or the physical board's power/RF quality. Access-point restart, DHCP
renewal, extended packet loss, task stack margins and long-running fan/RGB
operation remain the device validation checklist in `docs/TEST_PLAN.md`.

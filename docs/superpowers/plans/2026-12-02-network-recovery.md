# Network recovery implementation

- [x] Add and test fixed-capacity MQTT mailbox/worker boundary, including blocked transport and generation cancellation.
- [x] Integrate all MQTT operations through the worker; retain main-thread command/controller/NVS ownership and OTA exclusivity.
- [x] Add and test explicit Wi-Fi recovery policy; integrate events, deadlines and receiver lifecycle.
- [x] Add backward-compatible diagnostic fields and stable identity.
- [x] Advertise actual LAN availability with mDNS and shared OTA target identity.
- [ ] Run host safety tests and compile R2 plus locked LC25 targets; document evidence and physical validation limits.

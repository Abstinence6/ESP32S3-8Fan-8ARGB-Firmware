# PC host heartbeat (C6 Light, development)

USB after PING and typed LAN API 2 advertise `HOSTALIVE=1` in `VERSION?`.
Send `HOSTALIVE` every 2 seconds; expect `OK HOSTALIVE`. A valid heartbeat arms
an in-RAM lease for this controller. At 10 seconds without renewal, all ARGB
outputs are gated black. The next valid heartbeat clears only the standby gate;
manual OFF remains OFF. Saved scenes, geometry, NVS and brightness are not
modified by the lease. External RGB still has its independent frame timeout.
A new controller boot is unarmed until the first heartbeat, so existing
standalone installations remain compatible. Old clients do not arm the lease.
The lease is shared between the USB and explicitly enabled trusted LAN path;
no MQTT packet or malformed command refreshes it. The feature does not infer
motherboard power or control PWR_SW. Host and hardware tests remain necessary.

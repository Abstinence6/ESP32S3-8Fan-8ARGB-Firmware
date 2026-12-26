# C6 PC presence and native scene restoration

C6 keeps the last native lighting state independently of the manual BOOT scene
records. USB RGB and LAN DDP/E1.31 frames are temporary owners. When an external
frame expires, the controller restores the previous native mode, colors,
brightness and group membership for that channel only. It does not reclaim
another channel that still has an active stream. A later explicit OFF, group
replacement or group stop remains authoritative. Restoration does not write NVS.

## Policy

`PCPOLICY?` returns:

```text
PCPOLICY ENABLED=1 TIMEOUT_MS=30000 STARTUP=STANDALONE HOST_EVENTS=1 RESTORE_STREAM=1
```

Write the complete policy:

```text
PCPOLICY SET 1 30000 0 1 1
OK PCPOLICY_SAVED
```

The five values are enabled, timeout in milliseconds, wait-at-boot, host-events,
and restore-stream. Boolean values are exactly 0 or 1. Timeout is 5000..600000
in steps of 1000. Settings live in a separate versioned, checksummed
`pc-policy` record. Invalid input or a failed write leaves the current policy
unchanged; a corrupt/missing record uses defaults. Repeating the current policy
does not write flash.

With the default standalone startup, native lighting runs before the first
accepted PC heartbeat/frame. With WAIT startup, physical output stays dark
until fresh PC traffic. A timeout gates output without deleting the native
scene. Expiration latches through millis wrap; new accepted traffic renews the
lease. Master OFF, explicit native OFF and standby remain independent gates.

Disabling presence removes this output gate. Disabling stream restoration
selects the older behavior: expired external channels switch OFF and require
an explicit new scene/frame. These policies do not affect cooling control.

## Windows host observations

```text
PCHOST AWAKE
PCHOST SUSPEND
PCHOST SESSION_END
PCHOST UNKNOWN
PCHOST?
PCHOST STATE=AWAKE AGE_MS=0
```

Host observations are volatile, not written to NVS. With HOST_EVENTS enabled,
SUSPEND/SESSION_END gate output. A heartbeat alone does not override an observed
blocked host state; AWAKE renews presence and removes that host gate. The
controller still uses the traffic timeout if the PC cannot send a final event.

The Windows app reports observed suspend/resume and confirmed session-end
notifications. It does not infer sleep versus hibernation, or shutdown versus
restart. Physical motherboard PWR_LED state is a separate signal and remains the
authority for the PC power-switch interlock.

PCPOLICY/PCHOST are available over USB and paired authenticated LAN. Mutations
are refused during maintenance. MQTT exposes the policy through documented
`settings` topics, but MQTT lighting commands do not count as PC heartbeats.

## Validation

Native tests exercise per-member restoration, explicit OFF and replacement,
all native modes, policy persistence/failure/corruption, host gates and wrap.
Desktop/native tests exercise both USB and authenticated LAN. These do not
replace physical LED, PC power or Windows sleep/resume acceptance tests.

## Selectable presence source (PC_PROBE=1)

The app reads `PCPOLICY GET2` on USB or paired LAN. This adds `SOURCE` and
`IPV4` (unsigned decimal, high octet first) to the original policy response.
`PCPOLICY SET2 1 30000 1 1 1 3 3232235818` selects USB or 192.168.1.42.
The five original fields retain their order. Legacy queries keep their format,
and a legacy SET preserves the current source. The original NVS record remains
readable. Explicitly select Light before downgrading to a v1-only firmware.

| Source | Accepted renewal | IPv4 |
| --- | --- | --- |
| 0 | Existing Light heartbeat, accepted RGB traffic or AWAKE | 0 |
| 1 | USB PCHEARTBEAT or a valid USB RGB frame | 0 |
| 2 | Successful ICMP Echo reply from the configured PC | PC address |
| 3 | Either source 1 or source 2 | PC address |

The C6 probes only one private IPv4 host on its Wi-Fi subnet at 1 s intervals
with a 750 ms reply timeout. Self, network and broadcast addresses are excluded.
Wi-Fi loss and OTA pause probes. Allow ICMP Echo on the PC and reserve its IP.
No LAN remote control or running Light process is required for ping alone.
Windows host events, if enabled, still gate output independently until AWAKE.
Use WAIT for darkness before first contact. Ordinary queries never extend the timer.

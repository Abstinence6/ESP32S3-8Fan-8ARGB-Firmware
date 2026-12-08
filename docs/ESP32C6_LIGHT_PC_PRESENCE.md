# C6 Light: PC presence and automatic blackout

C6 Light preserves standalone lighting after boot. The first accepted PC
heartbeat or RGB frame arms a 30-second inactivity timeout. Losing that traffic
then blanks all ARGB outputs; receiving it again resumes the current lighting
state. This is a volatile output gate, independent of the master lighting gate,
PC standby, physical PC power input and MQTT PC power controls.

## USB and typed LAN protocol

`VERSION?` advertises `PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000`. A compatible PC app
sends the following command about every five seconds while connected:

```text
PCHEARTBEAT
OK PCHEARTBEAT
```

The command takes no arguments. It renews the 30-second deadline and enables
the presence gate immediately. It does not reset USB RGB input or change the
lighting mode. The typed LAN command uses the existing opt-in, framed control
connection; it also works while an external RGB stream owns a channel.

Readback does not renew the deadline:

```text
PCPRESENCE?
PCPRESENCE STATE=ALIVE TIMEOUT_MS=30000 REMAIN_MS=29800
```

`STATE` is `UNARMED`, `ALIVE` or `ABSENT`. `UNARMED` lasts from controller
startup until the first accepted heartbeat/frame; it does not expire and reports
zero remaining milliseconds. `ALIVE` means a heartbeat/frame was accepted within
the current deadline. `ABSENT` reports zero remaining milliseconds. The timeout is fixed; no setting
or absence state is written to NVS. Readback and ACK use each transport's normal
line endings. Extra arguments are rejected without renewing presence.

## Accepted traffic

Only `PCHEARTBEAT` and accepted PC RGB frames renew presence. This allows an
active OpenRGB sender to keep lighting enabled without a running Light app:

- USB frames must pass the enabled-session, length, deadline, CRC and channel
  checks before `ArgbController::setPixels()` accepts them.
- Direct LAN frames must pass the receiver opt-in, subnet, format, sequence,
  source lease and channel checks. E1.31 and DDP use the same accepted-pixel
  path. Duplicates, competing senders and expired or malformed frames do not
  renew presence.

`PING`, discovery, queries, other console commands, MQTT traffic and physical
PC power state do not count as a heartbeat. A broker or monitoring process
therefore cannot keep an abandoned PC session alive. Older Light clients cannot arm or renew this timeout with ordinary queries.
They retain standalone scene behavior until an accepted RGB stream arms it;
use the updated Light app for automatic presence with controller-rendered effects.
Accepted external RGB streams remain sufficient on their own.

## Preserved state and output timing

Blackout does not change scene modes, spatial groups, geometry, colors,
brightness, saved boot state or explicit OFF selections. Effects continue to
advance while their physical output is gated. A returning heartbeat restores
only outputs that would otherwise be enabled; it cannot undo a user OFF or the
separate master lighting gate. The normal renderer blanks/restores one strip
per visit, at most one strip every six milliseconds.

Temporary identification and first-pixel calibration are cancelled on timeout
and cannot reappear on wake. C6 blackout also takes priority over its temporary
warning overlay. The non-C6 safety/standby behavior is unchanged.

External frames retain their separate existing three-second stale-frame
timeout (and direct LAN retains its source lease). Expiry turns that external
channel off. A later heartbeat alone cannot replay the old pixel buffer or
restore the scene that the external stream displaced; a fresh RGB frame or an
explicit scene selection is required. Temporary RGB still never replaces the
saved scene in NVS.

## Verification

`python -m unittest discover -s test/python -p test_light_c6_effects.py -v`
checks the timer boundary and wrap, scene/OFF/NVS preservation, overlay
blackout, strict USB and LAN commands, and accepted versus rejected USB/DDP
traffic. The real console and socket paths compile for both CDC and UART with
mock GPIO/storage. Electrical timing, USB enumeration and physical LED output
require a device test.

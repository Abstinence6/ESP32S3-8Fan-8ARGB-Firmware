# C6 Light fan LED partitions

USB and typed LAN `VERSION?` advertise `FAN_GEOMETRY=1` when the controller
supports separate outer-ring and hub LED counts. Clients must check this
capability before offering a controller-side split.

## Wire contract

Both transports expose the same two records. Channel numbers are 1–8.

```text
FANLED? 2
FANLED CH=2 RING=20 HUB=10 LEDS=30

FANLED 2 20 10
OK FANLED
```

`ring` and `hub` are integers from 0 to 170. Their sum must be 1–170 and equal
the channel's current `STRIPCFG? LEDS` count. The channel must be assigned and
available. Extra arguments, negative values, stale totals and unavailable
channels are rejected without changing the record. A successful setter writes
the persistent record before changing RAM; the client must then query
`FANLED?` and verify the returned channel, total and both counts.

For a total-count change, first send `STRIP <ch> <count>`, then `FANLED` with the
new split, then read both configurations back. Keep that operation within one
host connection/session lock. The firmware checks the sum against its current
count on every setter; it does not trust a client's cached total. USB and LAN
commands are dispatched sequentially by the controller loop. Another client
can still replace the split between commands, so a setter ACK alone is not
readback confirmation.

Default geometry is all outer LEDs, `(current count, 0)`. A client changing a
zone to a strip explicitly saves that split. Ring-only and hub-only fans are
valid. `REVERSE` with an unchanged count preserves the split. A real count
change clears it persistently before changing the old strip configuration;
changing A → B → A cannot resurrect the old hub count.

Both transports reject a fan split mutation while a GPIO map awaits restart.
LAN also retains the existing OTA and external-stream ownership guards.

## Spatial sampling

The first `ring` logical pixels are on the outer circle; the next `hub` pixels
are on the inner circle. Spatial layouts 11–24 use this geometry. Other layouts,
single-channel effects and externally supplied RGB frames keep their existing
index/order behavior.

`argbeffects::fanSpatialPoint()` in `include/ArgbEffects.h` is the shared pure
reference for preview parity. For each logical LED, select its partition before
applying rotation or group reversal:

1. Set `n` to that partition's size and `i` to its local index.
2. Compute `shift = floor(rotationDegrees * n / 360)`.
3. Set `j = (i + shift) % n`. With group reversal, use `j = n - j - 1`.
4. Let `angle = 2π * j / n`; the local offset is
   `x = radius * sin(angle)`, `y = -radius * cos(angle)`.
5. Add the group's existing channel XY center.

The outer radius is 24 case units. The hub radius is `24 * 0.18 / 0.86`, matching
the preview's relative radii. LED zero is at the top, increasing indices run
clockwise, and case Y increases downward. Each partition has its own quantized
rotation and reversal; neither operation swaps outer and inner pixels. The
channel-level `REVERSE` setting is still the final output reversal over the
entire channel, so a preview must apply that physical mapping separately.

The all-outer path retains the historical renderer's calculations exactly.
The split path uses one sine/cosine recurrence per non-empty partition to avoid
per-LED trigonometry in the animation loop. Missing or invalid geometry falls
back to all-outer sampling. This extends the existing case-plane effects; it
does not add a depth coordinate to their field calculations.

## Persistence and compatibility

The independent `fan-leds` key in `argb-c6-light` stores a fixed-size record with
magic `FLD1`, version 1, reserved zero bytes, eight ring/hub pairs and an FNV-1a
checksum. The existing Config, manual groups and automatic last-lighting records
retain their layouts. Empty entries mean all outer at the current channel count.
Loading, rendering and setting the same split do not write flash.

A missing, truncated, corrupt or unknown-version record falls back to all-outer.
A valid record whose split no longer matches the current count, for example
after an older firmware changed it, is ignored and its invalidation is saved on
the next explicit geometry mutation. Geometry is loaded before restoring groups,
so automatic or manually saved spatial scenes use the persisted split at boot.

A failed FANLED write leaves the previous RAM and NVS split intact. Count changes
span two existing records: the split reset is saved first, then the strip count.
If the reset fails, the count does not change. If the subsequent count write
fails, the old count stays active with a persistent all-outer split; the command
reports failure, and readback reports that state. This order prevents stale
topology from reappearing across count changes without migrating the old ABI.

## Verification

`python -m unittest discover -s test/python -p test_light_c6_effects.py -v`
exercises the real USB parser for both CDC/UART compile settings, the typed LAN
service over a loopback socket, partition bounds, reboot persistence, NVS failure
paths, stale counts, output reversal and rendered spatial pixels. The native
checks use mocked GPIO and storage; they do not validate electrical wiring or
physical RMT timing.

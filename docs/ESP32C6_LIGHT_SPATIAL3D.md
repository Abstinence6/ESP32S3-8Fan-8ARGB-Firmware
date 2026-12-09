# C6 physical XYZ lighting

Layouts 0..24 keep their existing semantics. C6 adds eight physical 3D fields:

| ID | Field |
| --- | --- |
| 25 | X |
| 26 | Y |
| 27 | Z |
| 28 | XYZ diagonal |
| 29 | Radius from the box center |
| 30 | Three-axis grid |
| 31 | Rotating plane |
| 32 | Orbiting focus |

They use actual LED positions in millimeters, not channel numbers. A geometry
record stores each output's center, two orthonormal basis vectors and physical
size. FAN positions use outer radius 0.43 times diameter and hub radius 0.09
times diameter. Outer/hub ordering and phase are independent. STRIP positions
run along U over the physical length; a one-LED strip is at its center.

Box dimensions are 160..1000 mm on each axis. Centers are 0..1000 mm. Basis
components are integers -1000..1000; each basis norm squared must be
995000..1005000 and their dot product -3000..3000. Fan diameter is 40..300 mm;
strip length is 1..1000 mm. Normalized coordinates are clamped to the box.
Existing channel REVERSE remains the final output mapping.

## Wire contract

```text
SPATIAL3D?
SPATIAL3D VERSION=1 X=555 Y=250 Z=493 MASK=1
SPATIAL3D_CH CH=1 KIND=FAN CENTER=200,100,200 U=1000,0,0 V=0,0,1000 SIZE=120
...
SPATIAL3D_END
```

Readback always has eight channel rows; unconfigured rows use KIND=NONE.
MASK identifies channels with valid configured geometry.

```text
SPATIAL3D BOX 555 250 493
SPATIAL3D SET 1 FAN 200 100 200 1000 0 0 0 0 1000 120
OK SPATIAL3D_SAVED
```

Writes are strictly parsed before mutation and acknowledged only after a
successful save. The independent `spatial3d` record is versioned/checksummed.
Old strip, group and automatic-scene storage layouts are unchanged.

### Atomic whole-layout save

Firmware advertising `SPATIAL3D_TX=1` supports a full snapshot and a single
compare-and-swap apply over USB or authenticated paired LAN. The legacy query
and `BOX`/`SET` commands above remain compatible with existing clients.

```text
SPATIAL3D SNAPSHOT
SPATIAL3D VERSION=2 REV=123456789 X=555 Y=250 Z=493 MASK=1
SPATIAL3D_CH CH=1 KIND=FAN CENTER=200,100,200 U=1000,0,0 V=0,0,1000 SIZE=120
... eight ordered channel rows, as in VERSION=1 ...
SPATIAL3D_END

SPATIAL3D APPLY <REV> <X> <Y> <Z> <shape1> <shape2> <shape3> <shape4> <shape5> <shape6> <shape7> <shape8>
OK SPATIAL3D_SAVED REV=<new-content-token>
```

Each shape is eleven whitespace-separated fields, in fixed channel order:
`KIND cx cy cz ux uy uz vx vy vz size`. KIND is `FAN`, `STRIP`, or `NONE`.
`NONE` requires all ten numbers to be zero. There are exactly eight shapes,
including unchanged and unconfigured channels; no channel IDs or partial
updates are accepted. Using ordinary decimal numbers without leading zeros,
the complete scalar-width bound is 537 ASCII bytes before the line terminator.
The console and secure command limits accommodate
the full command. Missing/extra fields, invalid late rows, invalid axes and
out-of-range dimensions are rejected before any write.

`REV` is an unsigned 32-bit **content token**, computed from the existing
checked spatial record; it is not a monotonic counter or a history number.
It is stable across reboot, changes with legacy `BOX`/`SET` edits, and can repeat
when exactly the same configuration is restored. The NVS format remains the
original 192-byte version-1 blob, so an older firmware can still read it.
An APPLY with a stale token returns `ERR SPATIAL3D conflict`; read a new snapshot
and let the user review the change instead of retrying automatically. A changed
snapshot that collides with its current token is rejected. An unchanged
snapshot succeeds without another NVS write.

The controller validates all shapes, GPIO availability and the complete box,
then performs **one blob write** before replacing runtime geometry. Unavailable
channels can be carried through unchanged but cannot be edited. An active 3D
group's geometry cannot be cleared to NONE; stop that group first. Rejection or
an NVS failure leaves the previous runtime snapshot intact. NVS uses its normal
single-record commit behavior; there is no intermediate per-channel save.
The desktop checks the acknowledged token and reads back the complete snapshot
before reporting success. A lost acknowledgement is an unconfirmed result;
read back before any further write.

A group with layout 25..32 requires valid physical geometry for every selected
member. The existing FXGROUP wire fields remain compatible; its historical XY
coordinates are ignored by 3D layouts. The desktop merges selected shapes into
the full confirmed snapshot, applies geometry atomically and reads it back
before applying the group. Group effect parameters remain a separate operation;
a group-write failure does not undo a confirmed geometry save. On firmware
without `SPATIAL3D_TX=1`, geometry remains readable but the new desktop refuses
to fall back to a sequence of partial geometry writes.

## Rendering and validation

Moving fields use the existing speed/direction phase. The diagonal is the mean
of normalized X/Y/Z; radial fields use Euclidean distance; grid multiplies
three continuous triangular waves. The rotating plane and focus incorporate
all three coordinates. Fan rendering uses trigonometric recurrence per
partition to avoid trigonometry for every LED.

The public coordinate/index helpers are compared with actual rendering and
JavaScript preview across fan/strip shapes, orientations, ring/hub splits,
rotation and reversal. Firmware tests also cover full eight-channel saves,
strict parsing, late-row rejection, stale tokens, legacy-writer conflicts,
NVS failures, no-op writes, reboot, unchanged storage ABI and refusing a group
with missing geometry. Secure-LAN integration also covers full encrypted
snapshots above the old 512-byte command limit, a truncated encrypted frame,
stale revisions and snapshot reads during a pending GPIO restart. Hardware
acceptance is separate from these native and browser tests.

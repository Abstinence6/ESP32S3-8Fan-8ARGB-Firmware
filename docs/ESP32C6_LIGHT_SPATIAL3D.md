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

A group with layout 25..32 requires valid physical geometry for every selected
member. The existing FXGROUP wire fields remain compatible; its historical XY
coordinates are ignored by 3D layouts. Desktop uploads and reads back BOX and
each selected shape before applying the group. These are individual confirmed
writes, not an atomic whole-layout transaction. A failed later write leaves
earlier confirmed geometry intact and blocks the group update.

## Rendering and validation

Moving fields use the existing speed/direction phase. The diagonal is the mean
of normalized X/Y/Z; radial fields use Euclidean distance; grid multiplies
three continuous triangular waves. The rotating plane and focus incorporate
all three coordinates. Fan rendering uses trigonometric recurrence per
partition to avoid trigonometry for every LED.

The public coordinate/index helpers are compared with actual rendering and
JavaScript preview across fan/strip shapes, orientations, ring/hub splits,
rotation and reversal. Firmware tests also cover strict parsing, NVS failures,
reboot and refusing a group with missing geometry. Hardware acceptance is
separate from these native and browser tests.

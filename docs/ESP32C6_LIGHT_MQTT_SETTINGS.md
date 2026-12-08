# C6 Light MQTT and Home Assistant settings

The base topic remains `fanargb-c6-<device-id>`. Commands use QoS 0 and
retain=false. Retained, duplicate, fragmented, malformed, expired and
previous-session commands are rejected. The callback only enqueues bounded
typed commands; the controller loop applies them. Lighting/configuration
commands are refused during OTA and a pending GPIO restart.

Home Assistant discovery now includes 30 native effects, configured groups,
per-output settings and the global policy. States and attributes come from the
controller after application; controls are not optimistic. Removed outputs,
groups and disabled discovery receive retained empty discovery records.

## Output topics

Replace N with 1..8. Commands for unassigned outputs are refused.

| Suffix after `light/N/` | Payload |
| --- | --- |
| `set` | ON or OFF |
| `rgb/set` | R,G,B; selects Solid, preserving the historical contract |
| `brightness/set` | 0..255 |
| `effect/set` | Native effect name or ID 1..30; also OFF, SOLID, RAINBOW, REACTIVE, AUDIO |
| `speed/set` | 1..10 |
| `direction/set` | ON or OFF |
| `primary/set`, `secondary/set` | R,G,B, each 0..255 |
| `boot/set` | ON or OFF; explicitly saves the native FX draft and boot flag |
| `count/set` | 1..170 |
| `reverse/set` | ON or OFF |
| `ring_leds/set` | 0..current LED count; hub is the remaining count |

New native effect parameter commands refuse a group-owned or externally
streamed output. Parameter edits require an active native FX; explicit effect
selection can start it. Reactive activation requires an existing valid C6 host
source configuration; source 25..32 and fallback 0. Selecting a mode does not
invent a sensor or an audio feed.

Changing physical LED count or reversal follows the existing configuration
behavior and switches that output off. Start the desired scene after configuring
geometry. Boot/policy/geometry are persistent settings; runtime brightness is
not a per-packet flash write.

The effect list is shared with the firmware catalog: Gradient, Wave, Breathe,
Chase, Comet, Scanner, Rainbow drift, Plasma, Fire, Sparkle, Rain, Gradient flow,
Ripple, Starfield, Color wipe, Lava, Aurora, Noise, Dual comet, Collision,
Pulse train, Color bands, Theater chase, Twinkle fade, Fireflies, Meteor shower,
Ocean, Neon trail, Color shift and Interference.

## Group topics

Configured groups use `group/N/`: set, effect/set, brightness/set, speed/set,
direction/set, rgb/set or primary/set, secondary/set, layout/set and boot/set.
Effect names/IDs are the same 30 native patterns. Group discovery exposes OFF
plus these patterns. Layout is 0..32; XYZ layouts require previously verified
physical geometry.

ON/effect explicitly activates the configured group when its channels are
available. Parameter edits require the complete group to own its outputs.
A live external stream is not reclaimed by a group MQTT command. OFF stops
the group and updates the remembered native scene. Attributes report the
actual active member mask, membership/order, layout, phase, reversal and colors.

## Global topics

| Suffix after `settings/` | Payload |
| --- | --- |
| `master/set` | ON/OFF; output gate |
| `budget/set` | 100..20000 mA, also bounded by assigned LED idle current |
| `presence/set` | ON/OFF |
| `timeout/set` | 5..600 whole seconds |
| `wait_at_boot/set` | ON/OFF |
| `host_events/set` | ON/OFF |
| `restore_stream/set` | ON/OFF |

Each setting has a matching retained `.../state` topic.
`settings/attributes` reports master/standby/output gates, budget, PC presence,
observed host state, timeout/startup/event/restoration policy and XYZ box size.
MQTT does not renew PC presence. Turning the master gate on preserves the
underlying native scene and other independent gates.

Per-output attributes include native mode/group, count/reversal, outer/hub
partition, native FX configuration, reactive source/range/freshness, audio
configuration/freshness and physical XYZ geometry. Numeric discovery commands
use an integer template, so Home Assistant does not send unsupported decimal
payloads such as 5.0.

The existing state-gated PC Power/Force Off entities and their separate
availability rules remain in place. Physical PWR_LED feedback is not replaced
by the application's host lifecycle observations.

## Validation

The actual MQTT worker is exercised with synthetic broker events and controller
state, including parser boundaries, ownership, persistence failure, maintenance,
retained/replayed/stale commands and reconnect fencing. Discovery and attribute
payloads are independently parsed as JSON and checked against actual state.
A physical broker/board and full Home Assistant installation remain separate
acceptance tests.

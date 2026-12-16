# ESP32-C6 Light: PC power feedback and MQTT

The Home Assistant **PC Power** switch uses the configured motherboard PWR_LED
input as feedback. ON or OFF requests produce one 500 ms PWR_SW press only when
the confirmed current state differs from the requested state. **PC Force Off**
is a separate five-second hold and is available only while the input confirms
ON. Neither an MQTT command, an elapsed timer nor the PC application's heartbeat
sets the reported power state.

## Explicit PWR_LED polarity

USB `VERSION?` advertises `PC_STATE=1 PC_FORCE_MS=5000`. Configure the PC roles
through the existing [GPIO map](ESP32C6_LIGHT_PINCFG.md), then select the input
level which means that the motherboard's indicator is ON:

```text
PCSTATE POLARITY low
OK PCSTATE_SAVED
PCSTATE?
PCSTATE POLARITY=low STATE=unknown PWR_LED_LEVEL=NA
```

The setter accepts exactly `none`, `high` or `low`; query values are
`POLARITY=none|high|low`, `STATE=unknown|on|off` and `PWR_LED_LEVEL=NA|0|1`.
These are USB-only configuration and readback commands. The existing typed LAN
`PC STATUS` remains an electrical-level query and does not accept power pulses.

The polarity record is independent of the existing pin-map ABI and is stored
with a format version, GPIO binding and CRC. Missing, invalid or unreadable
records leave the interpretation unset. A successful setter commits and checks
exact NVS readback before applying the selection. The same confirmed selection
does not rewrite flash.

Changing the configured PWR_LED GPIO first persistently clears polarity. If that
clear fails, the map change is rejected. If the subsequent map write fails, the
input may remain unconfigured and must be read back. Changing A to B and then
back to A cannot revive A's previous polarity. The UI can save a new pin map,
save polarity for that configured pin, and then reboot; the state remains unknown
until the effective pin and stored binding match.

The selected ON level must remain steady for 100 ms; the OFF level for two
seconds. Each electrical transition, reboot or changed polarity starts a fresh
debounce and reports unknown in the meantime. This reports the wired indicator's
state, not OS readiness. The firmware does not infer polarity or PC power from
network connectivity, RGB traffic or application heartbeat.

## Home Assistant discovery and topics

The existing MQTT and discovery settings also control these entities. When both
PC GPIO roles are applied, discovery groups the switch and button under the same
FanARGB C6 Light device as the ARGB channels. Unset polarity keeps the controls
unavailable; disabled discovery or removed PC roles publish empty retained
discovery records for both entities.

For base `fanargb-c6-<device-id>`:

| Topic suffix | Direction | Payload |
| --- | --- | --- |
| `/pc/set` | Command | `ON` or `OFF` |
| `/pc/force_off/set` | Command | `PRESS` |
| `/pc/state` | Feedback | `ON`, `OFF`, or `None` for unknown |
| `/pc/availability` | Feedback | `online` or `offline` |
| `/pc/force_off/availability` | Feedback | `online` only when force can be accepted |
| `/availability` | Device availability and retained LWT | `online` or `offline` |

Discovery uses `homeassistant/switch/<base>/pc_power/config` and
`homeassistant/button/<base>/pc_force_off/config`. The switch declares
`state_topic` and `optimistic: false`; the button declares `payload_press: PRESS`.
Each entity requires both device and entity availability (`availability_mode:
all`). Fresh state is published before the device returns online after a new
MQTT connection. Transient unsettled feedback becomes the Home Assistant
`unknown` state; lost connectivity uses the MQTT last will. See the official
[MQTT switch](https://www.home-assistant.io/integrations/switch.mqtt/),
[MQTT button](https://www.home-assistant.io/integrations/button.mqtt/) and
[discovery](https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery)
schemas.

Commands are QoS 0 and non-retained. The parser rejects retained replays, packets
marked duplicate, other QoS levels, partial or oversized payloads, embedded NULs
and unknown routes. The MQTT task only queues typed commands. The main loop
rejects commands older than one second or belonging to an earlier connection;
only the main loop calls the GPIO power bridge.

Published feedback is also fenced by connection, configuration generation and
one-second snapshot age before each message. A reconnect or blocked publish
stops the remaining old snapshot. Any partial publication is followed by a full
fresh snapshot, so retained availability recovers even if the physical state
has returned to its previous value in the meantime.

An accepted short command remains latched until the debounced physical state
changes. Repeated payloads, reconnects and elapsed time cannot produce a second
short press while that same state persists. A failed normal shutdown can be
escalated once with the force button, which has its own latch. A brief unknown
reading does not clear either latch. There are no automatic retries.

## Pulse duration and feedback

The C6 Light direct interface uses a high-impedance unbiased input when idle
and an active-LOW open-drain sink during a 500 ms normal press or 5000 ms force
hold. The release timer must arm successfully before enabling the output;
failure leaves the pin high impedance. The timer does not guarantee release
during an MCU hang. PWR_LED uses a weak internal pull-up and a configured
polarity; a compatible low-side indicator normally uses `low`. Read the
[electrical requirements and wiring](ESP32C6_LIGHT_PINCFG.md#direct-connection-example-waveshare-esp32-c6-zero)
before connecting to the header. Pending GPIO changes, OTA and overlapping
requests still block pulses.
Updated USB `PC FORCE` uses the same confirmed-ON guard and force latch as MQTT;
explicit USB `PC PRESS` remains the existing short manual pulse.

ACPI defines power-button override after a hold longer than four seconds
([ACPI 6.6, section 4.8.2.2.1.3](https://uefi.org/sites/default/files/resources/ACPI_Spec_6.6.pdf)).
Five seconds replaces the earlier two-second force pulse. A motherboard with a
different configured override threshold may not turn off; the switch continues
to show the actual PWR_LED result and the firmware does not extend or retry the
hold.

Native validation covers the real C6 pin bridge and MQTT worker with mocked
GPIO/NVS, MQTT transport and one-shot timer:

```sh
python -m unittest discover -s test/python -p test_light_c6_pc_mqtt.py -v
```

These checks exercise pin changes and polarity rebinding, failed storage and
readback, both polarities, debounce and clock wrap, same-state no-ops, repeated
commands, force escalation, stale sessions, retained/duplicate packet rejection,
discovery JSON, unknown/offline state, and timer release independent of further
MQTT or GPIO polling. They also cover partial-publish recovery and reconnects or
delays during publication. They do not substitute for verification on the configured
physical motherboard interface.

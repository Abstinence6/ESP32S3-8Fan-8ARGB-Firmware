# C6 Light PC power pulse (development)

PWR_SW is assigned through the existing GPIO role table. Save the map and reboot to activate it. On supported firmware, the optocoupler input is inactive LOW and receives a HIGH pulse for 500 ms (`PC PRESS`) or 2000 ms (`PC FORCE`). The PC application requires a current USB session and an explicit confirmation for each pulse. The returned acknowledgement confirms command acceptance only, not that the PC powered on or off. No automatic retry follows a lost acknowledgement.

The physical interface must be an optically isolated 3.3 V input with an independently enforced hardware maximum pulse duration, including during stalled firmware, reset, boot and loss of supply. Firmware cannot provide an electrical fail-safe guarantee. The user has stated that such a hardware limiter is present; it has not been measured. GPIO assignments must not conflict with ARGB, USB, or reserved pins. PWR_LED is a raw debounced electrical level, not a confirmed power state.

`PC_PULSE=1` indicates support. With no mapped PWR_SW or a pending GPIO map, the controller rejects the pulse. If a timer cannot be armed, the output remains LOW. A command during an active pulse is rejected. The timer releases the output asynchronously; an external hardware limiter is still mandatory. LAN control is deliberately not exposed by this development version.

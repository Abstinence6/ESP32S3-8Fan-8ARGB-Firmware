# ESP32 web dashboard

Open `http://<controller IPv4>:8080/` on the trusted local network, when the firmware build supports Web Control and it is enabled. The dashboard has four workspaces: **Cooling** shows mode, requested versus applied PWM, requested versus measured RPM, and fresh temperature and its observed source. It offers Auto, manual PWM and fixed RPM when the controller allows them. **Lighting** controls per-output modes, color and brightness and existing group scenes; controls do not save scenes to NVS. **Graphs** plots the selected channel's PWM, RPM and temperatures from the last 120 seconds of real ESP32 responses received in that tab. Missing readings and interrupted polling leave gaps; a backwards controller clock clears the history. **Settings** contains diagnostics and fault reset, installed firmware information and the existing 2.5D case layout synchronized with portable metadata in ESP32 NVS. This is not full Windows feature parity.

## Canonical readback (schema 1)

- **HTTP:** `GET /api/state` returns `schema`, `release`, `uptime` (seconds), `uptimeMs`, `pwmFrequency` (Hz, `0` if the PWM driver reports a fault), `dcReady`, `lightingOutputEnabled`, `fans`, `lights`, `groups` and `faultHistory`. Arrays are indexed by channel or group slot minus one. `faultHistory` contains one-based `channel`, numeric `code` and event `uptime` in seconds.
- **MQTT:** `<device>/channel/N/readback` publishes `{"schema":1,"channel":N,"uptimeMs":…, "fan":{…},"light":{…},"group":{…}}` per channel, about every two seconds when connected, without retention. `fan`, `light` and group slot `N` have the same fields as the corresponding HTTP entries. Use local receipt age and `<device>/availability`; a missing update is not an unchanged value. Legacy MQTT topics remain available.
- **USB / LAN Control:** Probe `VERSION?` for `READBACK=1`; `READBACK N` returns one `READBACK <JSON>` line with the same channel object as MQTT and a `READBACK_END` terminator. `READBACK` without an argument returns eight one-based channel records with a common `uptimeMs` before the terminator. Accept only the requested record(s) with the terminator; do not mistake command acknowledgment or buffered data for a verified snapshot. Older firmware can retain its existing `STATUS` / `HEALTH` behavior; do not infer missing setpoints from applied values. `uptimeMs` is a 32-bit device clock and can reset or wrap; it is not wall-clock time.

| Fan field | Meaning |
| --- | --- |
| `mode` | `auto`, `manual`, `rpm`, `calibration`, `pump`, or `null` when unavailable (legacy MQTT spells fixed RPM `fixed_rpm`) |
| `pumpState`, `pumpMinRpm`, `pumpRunPwm` | Present only in pump mode: live verification state and commissioned minimum RPM / running duty. Provisioning is USB-only. See [Dedicated pump mode](PROTOCOL.md#dedicated-pump-mode). |
| `dutyRequest`, `rpmRequest` | Controller's actual manual-duty percent or fixed RPM setpoint, respectively, across transports. `null` outside the respective mode. Not a client identity or evidence of which command won. |
| `pwm`, `rpm` | Driver's applied duty percent and latest reliable TACH measurement. `rpm: null` means unavailable, not zero RPM; `pwm: null` means channel unavailable. No independent electrical measurement of PWM is implied. |
| `temp`, `temp2` | Latest fresh sensor samples, in tenths of a degree Celsius; absent/stale sample is `null`. |
| `tempSource`, `temp2Source` | `usb` (console input via USB **or** LAN Control), `ds18b20`, `ntc`, `mqtt`, or `null` when no fresh sample exists. These sources describe temperature only. No command owner/source is reported. |
| `reason` | Observable guard or operating state, not attribution for the last PWM write: `unavailable`, `calibration`, `pwm_fault`, `pc_standby`, `master_stop`, `fault`, `pump_fault`, `pump_config`, `overheat`, `sensor`, `dc_lock`, `spinup`, `stop_blocked`, or `null` when no listed guard is observed. No conclusion about convergence, ramping, or motors is implied by `null`. |
| `available`, `canSetAuto`, `canSetDuty`, `partialPwm`, `canSetRpm`, `fault`, `resetAllowed` | Live availability and qualification hints. Mutating handlers always recheck controller guards. |

Lighting reports `available`, `mode`, `brightness`, `pattern`, `group`, `solidColor` (the controller's solid RGB setting, not measured pixels), and `outputEnabled` (logical output gate and mode, not actual light emission). Group state reports `configured`, `outputEnabled`, `fullActive`, active `mask`, and configured scene `pattern`, `brightness` and `speed`. Scene fields are not telemetry of external frames, transient overlays or current-limited output.

Browser writes use the existing allowlisted `POST /api/action` and check matching state after the acknowledgment. A matching setpoint is not proof that protection allowed that output. On a failed state read, controls are disabled until a successful read; uncertain POSTs are not retried automatically.

## Reset a fan fault

Open **Налаштування → Діагностика** (or the alert in the header). Fix the physical cause first, then select **Скинути аварію** on the affected channel and read the confirmation. The controller clears only that channel's current stall or pump startup/TACH latch and starts a new 100% spin-up, including fresh startup verification for a pump. It does not change the configured operating mode or erase fault history. The thermal, sensor, and stall protections remain active; the fault can recur if the underlying cause persists. A blocked or unavailable channel cannot be reset. Calibration and master/standby pauses block the operation. Historical overheat or sensor events are not resettable latches.

The browser reads fresh state before confirmation, makes one POST, checks the exact channel and readback in the acknowledgement, then fetches `/api/state` again to verify the same channel is no longer latched. A timeout or inconsistent response is not shown as success and is never retried automatically. Firmware also checks availability and latch state immediately before mutation in the single hardware-control task.

### Local HTTP contract

- `POST /api/fault/reset` accepts exactly `channel=N&confirm=1` with a single digit `N` (1–8), exact numeric `Host: <controller IPv4>:8080`, exact `Origin: http://<controller IPv4>:8080`, `X-FanARGB-Local: 1` and a matching `Content-Length`. It is not an MQTT command or a generic serial-console bridge. The server does not support CORS.
- `200` includes `ok: true`, the one-based `channel`, `fault: false` and `pwm: 100` after reading back the internal latch and commanded duty. This does not prove actual fan speed; verify RPM and physical operation separately. `409` includes one of `unavailable`, `not_faulted`, `blocked` or `unconfirmed`. Missing or wrong origin/host/local header is forbidden; invalid framing or body is rejected.
- These guards are for browser request integrity; they are not authentication. A LAN client can construct raw HTTP requests. Do not expose Web Control to the Internet or untrusted networks.

## Firmware updates

The browser Firmware page is intentionally read-only. The keyless Web Control listener has no upload or rollback route and must not reveal the OTA key. Existing LAN OTA is provisioned separately over USB, stores its desktop credential with Windows DPAPI, and uses a short-lived, single-use challenge and an HMAC over operation, target, length and application SHA-256 on port 8765. A future browser update path needs a separate, authorized pairing and key-storage design and authenticated upload transport compatible with browser origin and secure-context restrictions. It must preserve target/image validation, maintenance interlocks, fail-ON behavior and post-boot version verification. Use the existing FanARGBControl Wi-Fi OTA or USB workflow in the meantime; see [LAN OTA](LAN_OTA.md).

## Offline checks

From the firmware repository root (no ESP32, broker or publish required):

```sh
out=$(mktemp)
g++ -std=c++17 -Wall -Wextra -Werror -DFAN_DC_PWM_VALIDATED=1 \
    -Itest/native/mock -Iinclude test/native/mock/Arduino.cpp \
    src/FanController.cpp src/CoolingController.cpp test/web/test_fault_reset.cpp -o "$out" \
    && "$out"
rm -f "$out"
uv tool run --from playwright playwright install chromium --only-shell
uv run --no-project --with playwright python test/web/test_dashboard_browser.py
```

The native test uses the actual fan/cooling code and simulated TACH. The Chromium test uses a loopback fixture, verifies the browser's real `Origin` header and exercises the embedded HTML; it does not connect to a controller. To run the separate existing cross-language 2.5D/layout test, point `PYTHONPATH` to a checkout of the Windows app containing `pc_app/portable_metadata.py`, then run `node test/web/test_layout.mjs`.

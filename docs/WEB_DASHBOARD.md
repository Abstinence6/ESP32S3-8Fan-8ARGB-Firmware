# ESP32 web dashboard

Open `http://<controller IPv4>:8080/` on the trusted local network, when the firmware build supports Web Control and it is enabled. The dashboard has three workspaces aligned with desktop navigation: Cooling, Lighting and Settings. Cooling displays RPM and temperature only when firmware reports usable readings, and offers automatic mode and manual PWM. Lighting controls per-output effects, color and brightness and existing group scenes. Settings contains live diagnostics, installed firmware information and the existing 2.5D case layout synchronized to portable metadata in ESP32 NVS. This is not full Windows feature parity.

## Reset a fan fault

Open **Налаштування → Діагностика** (or the alert in the header). Fix the physical cause first, then select **Скинути аварію** on the affected FAN channel and read the confirmation. The controller clears only that channel's current latched stall and uses the existing 100% spin-up routine. It does not change the configured operating mode or erase fault history. The thermal, sensor, and stall protections remain active; the fault can recur if the underlying cause persists. A blocked or unavailable channel cannot be reset. Calibration and master/standby pauses block the operation. Historical overheat or sensor events are not resettable latches.

The browser reads fresh state before confirmation, makes one POST, checks the exact channel and readback in the acknowledgement, then fetches `/api/state` again to verify the same channel is no longer latched. A timeout or inconsistent response is not shown as success and is never retried automatically. Firmware also checks availability and latch state immediately before mutation in the single hardware-control task.

### Local HTTP contract

- `GET /api/state` returns the existing live readings, per-channel `resetAllowed`, and read-only `faultHistory` (`channel`, numeric `code` and event `uptime` in seconds). Channel numbers are one-based.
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

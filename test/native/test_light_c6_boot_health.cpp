#include "../../src/Light/C6Ota.h"
#include "Arduino.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <cassert>
#include <iostream>

FakeTimer testTimer{};
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
extern "C" bool verifyRollbackLater();
#endif

using namespace lightota;

static void reset(bool pending = false, bool fallback = true, uint32_t now = 100) {
    disarm();
    runningSlot = bootSlot = &slot0;
    runningState = pending ? ESP_OTA_IMG_PENDING_VERIFY : ESP_OTA_IMG_VALID;
    stateResult = confirmResult = rollbackResult = stateAfterConfirmResult = ESP_OK;
    confirmReadbackValid = true;
    hasFallback = fallback;
    confirmations = rollbacks = 0;
    testTimer.fail = false;
    didRestart = false;
    bootBegin(now);
}

static std::string status(uint32_t now = 100) {
    Serial.out.clear(); bootStatus(Serial, now); return Serial.out;
}
static bool contains(const char* text) { return status().find(text) != std::string::npos; }
static void settle(uint32_t now = 100) {
    for (unsigned i = 1; i <= 4; ++i) bootPoll(now + i * 500U);
}

int main() {
    reset();
    assert(contains("STATE=CHECKING REASON=STARTUP"));
    assert(contains(" ELF=000102030405060708090a0b0c0d0e0ff0f1f2f3f4f5f6f7f8f9fafbfcfdfeff ACTIVE=65536"));
    assert(!armSecure(100, true, 0x0200007fU, "1024", std::string(64, 'a').c_str()));
    settle(); // Completed loops cannot substitute for setup completion.
    assert(contains("STATE=CHECKING"));
    bootReady(true);
    bootPoll(2100); // Elapsed time alone is insufficient: need four completed loops.
    assert(contains("STATE=CHECKING REASON=SETTLING"));
    bootPoll(2101); bootPoll(2102); bootPoll(2103);
    assert(contains("STATE=HEALTHY REASON=NONE"));
    assert(contains(" PENDING=0"));
    assert(!confirmations && !rollbacks);

    // An initial serial install has no otadata state and no previous image.
    reset(false, false);
    stateResult = ESP_ERR_NOT_FOUND;
    bootBegin(100);
    bootReady(true); settle();
    assert(contains("STATE=HEALTHY REASON=NONE"));
    assert(contains(" ROLLBACK=0 PENDING=0"));
    assert(!confirmations && !rollbacks && !didRestart);

    reset(); bootReady(false); settle();
    assert(contains("STATE=FAILED REASON=LOCAL_INIT"));
    assert(!confirmations && !rollbacks);
    bootReady(true); settle(); // A subsequent caller cannot clear a failed check.
    assert(contains("STATE=FAILED"));

    reset(); bootPoll(15100);
    assert(contains("STATE=FAILED REASON=TIMEOUT"));
    assert(!confirmations && !rollbacks);

    reset(false, false, UINT32_MAX - 999U);
    bootReady(true); settle(UINT32_MAX - 999U);
    assert(contains("STATE=HEALTHY")); // Millis rollover is not a timeout.

    reset(); bootSlot = &slot1; bootBegin(100);
    assert(contains("STATE=FAILED REASON=PARTITIONS"));
    assert(!confirmations && !rollbacks);

    reset(); stateResult = ESP_FAIL; bootBegin(100);
    assert(contains("STATE=FAILED REASON=OTA_STATE"));
    assert(!confirmations && !rollbacks);

    reset(true, false); bootReady(false);
    assert(contains("STATE=FAILED REASON=LOCAL_INIT"));
    assert(contains(" ROLLBACK=0 PENDING=1"));
    assert(!confirmations && !rollbacks && !didRestart); // No reset loop without fallback.

#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    assert(verifyRollbackLater());
    reset(true);
    assert(contains(" ROLLBACK=1 PENDING=1"));
    assert(testTimer.micros == 15000000U);
    bootReady(true);
    bootPoll(600); bootPoll(1100); bootPoll(1600);
    assert(!confirmations && contains("STATE=CHECKING"));
    bootPoll(2100);
    assert(confirmations == 1 && !rollbacks && runningState == ESP_OTA_IMG_VALID);
    assert(contains("STATE=HEALTHY REASON=NONE") && contains(" PENDING=0"));
    assert(testTimer.micros == 0);
    testTimer.callback(testTimer.arg); // A queued callback after cancellation is harmless.
    assert(!didRestart);
    settle(3000); assert(confirmations == 1); // Confirmation is one-time.

    reset(true); bootReady(false);
    assert(contains("STATE=FAILED REASON=LOCAL_INIT"));
    assert(!confirmations && rollbacks == 1 && didRestart);

    reset(true); bootReady(true); confirmResult = ESP_FAIL; settle();
    assert(contains("STATE=FAILED REASON=CONFIRM"));
    assert(confirmations == 1 && rollbacks == 1 && didRestart);

    reset(true); bootReady(true); confirmReadbackValid = false; settle();
    assert(contains("STATE=FAILED REASON=CONFIRM"));
    assert(confirmations == 1 && rollbacks == 1 && didRestart);

    // A successful validity write followed by a read error cannot invalidate
    // the now-valid app. It remains failed/unconfirmed to the PC.
    reset(true); bootReady(true); stateAfterConfirmResult = ESP_FAIL; settle();
    assert(contains("STATE=FAILED REASON=CONFIRM"));
    assert(confirmations == 1 && runningState == ESP_OTA_IMG_VALID && !rollbacks && !didRestart);

    reset(true); rollbackResult = ESP_FAIL; bootReady(false);
    assert(contains("STATE=FAILED REASON=LOCAL_INIT"));
    assert(rollbacks == 1 && !didRestart);

    reset(true); testTimer.callback(testTimer.arg);
    assert(didRestart && !confirmations); // Covers a setup/loop that never returns.

    reset(true); testTimer.fail = true; bootBegin(100);
    assert(contains("STATE=FAILED REASON=WATCHDOG"));
    assert(rollbacks == 1 && didRestart);

    reset(true, false); bootReady(true); settle();
    assert(contains("STATE=HEALTHY REASON=NONE"));
    assert(confirmations == 1 && !rollbacks && !didRestart);
#else
    reset(true); bootReady(true); settle();
    assert(contains("STATE=FAILED REASON=ROLLBACK_DISABLED"));
    assert(!confirmations && !rollbacks && !didRestart);
#endif
    std::cout << "PASS: C6 boot health, confirmation, startup deadline and recovery boundaries\n";
}

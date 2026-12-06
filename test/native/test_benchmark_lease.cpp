#include <cassert>
#include <iostream>
#include "CoolingController.h"
#include "PinMapSettings.h"

int main() {
    Preferences::reset();
    assert(pinmap::settings().begin());
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans, Serial);
    assert(cooling.begin());
    using Duty = CoolingController::BenchmarkDuty;
    using Reason = CoolingController::BenchmarkEligibility;
    constexpr uint8_t selected = 0b101;
    constexpr uint32_t owner = 31;
    const Duty duty = {70, 0, 80};
    const auto tick = [&](uint32_t elapsed, unsigned first, unsigned third, int temp = 350) {
        mock::currentMs += elapsed;
        if (temp >= 0) {
            cooling.setHardwareTemperature(0, temp, millis());
            cooling.setHardwareTemperature(2, temp, millis());
            if (cooling.hasTemperature(3)) cooling.setHardwareTemperature(3, temp, millis());
        }
        mock::pulse(pinmap::tachPin(0), first);
        mock::pulse(pinmap::tachPin(2), third);
        fans.update(millis());
        cooling.update(millis());
    };
    assert(cooling.benchmarkEligibility(1, millis()) == Reason::Unavailable);
    tick(1000, 40, 40);
    if (fans.dcHardwareAvailable()) assert(cooling.benchmarkEligibility(0, millis()) == Reason::Spinup);
    for (int i = 0; i < 4; ++i) tick(1000, 40, 40);
    const auto writes = Preferences::writeCount();
    if (!fans.dcHardwareAvailable() || !CoolingController::kBenchmarkLeaseTestEnabled) {
        assert(!cooling.startBenchmarkLease(owner, selected, duty, millis()));
        if (!fans.dcHardwareAvailable()) {
            assert(cooling.benchmarkEligibility(0, millis()) == Reason::PwmUnavailable);
            assert(fans.getPercent(0) == 100 && fans.getPercent(2) == 100);
        } else assert(cooling.benchmarkEligibility(0, millis()) == Reason::Ready);
        assert(Preferences::writeCount() == writes);
        return 0;
    }
    assert(cooling.benchmarkEligibility(0, millis()) == Reason::Ready);
    assert(cooling.setManual(0, 70));
    assert(cooling.benchmarkEligibility(0, millis()) == Reason::NotAuto);
    assert(!cooling.startBenchmarkLease(owner, selected, duty, millis()));
    assert(cooling.setAuto(0));
    tick(1000, 40, 40);
    assert(cooling.benchmarkEligibility(3, millis()) == Reason::Temperature);
    cooling.setHardwareTemperature(3, 350, millis());
    assert(cooling.benchmarkEligibility(3, millis()) == Reason::Tach);
    // A still-valid legacy watchdog input may be an already stale probe sample.
    cooling.setHardwareTemperature(0, 350, millis(), false, millis() - CoolingController::kBenchmarkProbeMaxAgeMs);
    assert(cooling.temperatureFresh(0, millis()));
    assert(cooling.benchmarkEligibility(0, millis()) == Reason::Temperature);
    assert(!cooling.startBenchmarkLease(owner, selected, duty, millis()));
    cooling.setHardwareTemperature(0, 350, millis());
    const auto baseline = cooling.curve(0)[0];
    assert(!cooling.startBenchmarkLease(owner, 0b11, duty, millis()));
    assert(!cooling.startBenchmarkLease(0, selected, duty, millis()));
    assert(!cooling.startBenchmarkLease(owner, selected, Duty{50, 0, 0}, millis()));
    assert(!cooling.startBenchmarkLease(owner, selected, Duty{50, 0, 101}, millis()));
    assert(!cooling.benchmarkReadback(owner, 1).id);
    const auto id = cooling.startBenchmarkLease(owner, selected, duty, millis());
    assert(id);
    assert(!cooling.startBenchmarkLease(owner + 1, selected, duty, millis()));
    assert(!cooling.benchmarkReadback(owner + 1, id).id);
    assert(!cooling.benchmarkReadback(owner, id + 1).id);
    auto state = cooling.benchmarkReadback(owner, id);
    assert(state.id == id && state.mask == selected && state.requested == duty);
    assert(state.applied[0] != duty[0] && state.applied[1] == 0);
    assert(!cooling.setBenchmarkDuty(owner, id, Duty{90, 0, 101}, millis()));
    assert(!cooling.setBenchmarkDuty(owner + 1, id, Duty{90, 0, 91}, millis()));
    assert(cooling.benchmarkReadback(owner, id).requested == duty);
    const Duty nextDuty = {65, 0, 87};
    assert(cooling.setBenchmarkDuty(owner, id, nextDuty, millis()));
    tick(1000, 40, 40);
    state = cooling.benchmarkReadback(owner, id);
    assert(state.requested == nextDuty && state.applied == nextDuty);
    assert(fans.getPercent(0) == 65 && fans.getPercent(2) == 87);
    const auto gpioDuty = [](uint8_t percent) {
        const uint32_t duty255 = (percent * 255U + 50U) / 100U;
        return board::kPwmDriverInverts ? 255U - duty255 : duty255;
    };
    assert(mock::duty[0] == gpioDuty(65) && mock::duty[2] == gpioDuty(87));
    assert(cooling.mode(0) == CoolingController::Mode::Auto && cooling.manualDutyRequest(0) == -1);
    assert(!cooling.cancelBenchmarkLease(owner, id + 1));
    cooling.benchmarkOwnerDisconnected(owner + 1);
    assert(cooling.benchmarkReadback(owner, id).id == id);
    assert(cooling.cancelBenchmarkLease(owner, id));
    assert(!cooling.benchmarkReadback(owner, id).id);
    assert(fans.getPercent(0) == 100 && fans.getPercent(2) == 100);
    assert(cooling.curve(0)[0].tempC == baseline.tempC && cooling.curve(0)[0].pwm == baseline.pwm);
    tick(1000, 40, 40);
    assert(fans.getPercent(0) < 100 && fans.getPercent(2) < 100); // normal Auto ramps again
    assert(!cooling.setBenchmarkDuty(owner, id, nextDuty, millis()));
    const auto next = cooling.startBenchmarkLease(owner, selected, duty, millis());
    assert(next && next != id && !cooling.cancelBenchmarkLease(owner, id));
    cooling.benchmarkOwnerDisconnected(owner);
    assert(!cooling.benchmarkReadback(owner, next).id && fans.getPercent(0) == 100);
    const auto expiring = cooling.startBenchmarkLease(owner, selected, duty, millis());
    assert(expiring);
    for (uint32_t ms = 1000; ms < CoolingController::kBenchmarkLeaseMs; ms += 1000) {
        tick(1000, 40, 40);
        assert(cooling.benchmarkReadback(owner, expiring).id == expiring);
    }
    mock::currentMs += 1000;
    assert(!cooling.setBenchmarkDuty(owner, expiring, nextDuty, millis())); // cannot revive before update
    assert(!cooling.benchmarkReadback(owner, expiring).id && fans.getPercent(0) == 100);

    tick(1000, 40, 40);
    const auto autonomous = cooling.startBenchmarkLease(owner, selected, duty, millis());
    assert(autonomous);
    for (uint32_t ms = 1000; ms < CoolingController::kBenchmarkLeaseMs; ms += 1000) tick(1000, 40, 40);
    tick(1000, 40, 40, -1);
    assert(!cooling.benchmarkOwnsCooling()); // poll/tick expires even with no owner operations
    assert(fans.getPercent(0) >= 98 && fans.getPercent(2) >= 98);

    const auto stale = cooling.startBenchmarkLease(owner, selected, duty, millis());
    assert(stale);
    tick(1000, 40, 40, -1);
    assert(cooling.benchmarkOwnsCooling());
    for (uint32_t ms = 1000; ms < CoolingController::kBenchmarkProbeMaxAgeMs; ms += 1000) tick(1000, 40, 40, -1);
    assert(!cooling.benchmarkOwnsCooling() && cooling.temperatureFresh(0, millis()));
    assert(cooling.benchmarkEligibility(0, millis()) == Reason::Temperature);
    assert(Preferences::writeCount() == writes);

    tick(1000, 40, 40);
    const auto lostTach = cooling.startBenchmarkLease(owner, selected, duty, millis());
    assert(lostTach);
    tick(1000, 40, 0); // selected FAN3 window is invalid; FAN1 also relinquishes its request
    assert(!cooling.benchmarkReadback(owner, lostTach).id);
    assert(fans.getPercent(0) >= 98 && fans.getPercent(2) >= 98);
    assert(cooling.benchmarkEligibility(2, millis()) == Reason::Tach);
    tick(1000, 40, 40);
    assert(cooling.setPump(2, 900, 60));
    assert(cooling.benchmarkEligibility(2, millis()) == Reason::NotAuto);
    assert(!cooling.startBenchmarkLease(owner, selected, duty, millis()));
    assert(cooling.pumpState(2) == CoolingController::PumpState::Starting && fans.getPercent(2) == 100);
    const auto withPump = cooling.startBenchmarkLease(owner, 0b001, Duty{70}, millis());
    assert(withPump);
    for (int i = 0; i < 4; ++i) tick(1000, 40, 40);
    assert(cooling.pumpState(2) == CoolingController::PumpState::Running && fans.getPercent(2) == 60);
    assert(cooling.cancelBenchmarkLease(owner, withPump) && fans.getPercent(2) == 60);
    const auto pumpFails = cooling.startBenchmarkLease(owner, 0b001, Duty{70}, millis());
    assert(pumpFails);
    tick(1000, 40, 0);
    assert(cooling.pumpState(2) == CoolingController::PumpState::Fault && fans.getPercent(2) == 100);
    assert(!cooling.benchmarkReadback(owner, pumpFails).id && fans.getPercent(0) == 100);
    std::cout << "PASS: exclusive RAM-only benchmark lifecycle, atomic requests, applied readback and restoration\n";
}

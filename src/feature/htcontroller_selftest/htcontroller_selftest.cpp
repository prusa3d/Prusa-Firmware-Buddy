/// @file
#include "htcontroller_selftest.hpp"

#include <Marlin/src/Marlin.h>
#include <common/fsm_base_types.hpp>
#include <config_store/store_instance.hpp>
#include <feature/chamber/chamber.hpp>
#include <feature/chamber/xl_chamber_cooling.hpp>
#include <feature/safety_timer/safety_timer.hpp>
#include <htcontroller/modbus.hpp>
#include <logging/log.hpp>
#include <marlin_server.hpp>
#include <marlin_server_types/fsm/htcontroller_selftest_phases.hpp>
#include <module/temperature.h>
#include <puppies/htcontroller.hpp>
#include <pwm_utils.hpp>
#include <raii/scope_guard.hpp>
#include <selftest/selftest_invocation.hpp>
#include <test_result.hpp>
#include <common/timing.h>

#include <algorithm>
#include <cmath>
#include <expected>
#include <optional>
#include <variant>

LOG_COMPONENT_REF(Selftest);

namespace htcontroller_selftest {

namespace {

    using buddy::Temperature;
    using buddy::puppies::htcontroller;
    using Failure = HtControllerSelftestFailure;
    using Phase = PhaseHtControllerSelftest;

    /// The fan over the heater element. The second fan position is not fitted.
    constexpr size_t monitored_fan = 0;
    /// Time for the fan to reach its full speed
    constexpr int32_t fan_spin_up_ms = 5000;
    /// Relaxed on purpose: 3350 and 4770 rpm were measured at full speed on two units
    constexpr uint16_t fan_rpm_min = 1000;
    constexpr uint16_t fan_rpm_max = 10000;

    /// The heating starts at or below this chamber temperature. A warmer chamber is too hot to work in.
    constexpr Temperature start_temp_max = 50;
    /// Well below the start limit, so the enclosure fan does not slow down near it
    constexpr Temperature cooldown_target = start_temp_max - 10;
    static_assert(buddy::XlChamberCooling::mode(cooldown_target) == buddy::XlChamberCooling::Mode::cooling);
    /// Short on purpose: nobody should wait long at a printer with a chamber this warm
    constexpr int32_t cooldown_time_limit_ms = 5 * 60 * 1000;

    /// Rise the chamber sensor has to show for the test to pass. The chamber air warms slowly, a larger rise makes
    /// the test long.
    constexpr Temperature chamber_rise_k = 3;
    /// Rise each of the two heater sensors has to show for the test to pass
    constexpr Temperature heater_rise_k = 5;

    /// The highest target: the heater runs at full power for the whole test
    constexpr Temperature heating_target = htcontroller::modbus::chamber_target_temp_max / 10;
    static_assert(start_temp_max + chamber_rise_k < heating_target);
    /// The hot bed makes the chamber rise faster. The test does not wait for it.
    constexpr int16_t bed_target_c = BED_MAXTEMP - BED_MAXTEMP_SAFETY_MARGIN;
    /// A well closed enclosure needs about 2 min. The limit leaves room for a poorly insulated one.
    constexpr int32_t heating_time_limit_ms = 15 * 60 * 1000;

    /// Stricter than printing, which lets the controller retry: a heater that showed no load once has not passed
    constexpr uint16_t heater_fault_mask = htcontroller::modbus::fault_latched_mask | htcontroller::modbus::fault_retry_mask
        | htcontroller::modbus::fault_held_mask;

    struct Readings {
        Temperature chamber;
        Temperature outlet;
        Temperature ribs;
    };

    /// The uncorrected chamber thermistor is used: the corrected value follows the bed temperature
    std::optional<Readings> read_temperatures() {
        const auto status = htcontroller.get_status();
        if (!status.has_value() || !status->chamber_temp.has_value() || !status->outlet_temp.has_value() || !status->ribs_temp.has_value()) {
            return std::nullopt;
        }
        return Readings { .chamber = *status->chamber_temp, .outlet = *status->outlet_temp, .ribs = *status->ribs_temp };
    }

    /// \returns why the heater cannot be tested right now, nullopt if it can
    std::optional<Failure> blocking_failure() {
        if (!htcontroller.is_enabled()) {
            return Failure::not_ready;
        }
        const uint16_t faults = htcontroller.fault_flags();
        // The fan fault stays until the controller is reset, so a repeated test names the fan again
        if ((faults & htcontroller::modbus::fault_fan) != 0) {
            return Failure::fan;
        }
        if ((faults & heater_fault_mask) != 0 || buddy::chamber().heater_held()) {
            return Failure::heater_fault;
        }
        return std::nullopt;
    }

    struct Aborted {};
    /// Why the test ended before it passed
    using Stop = std::variant<Failure, Aborted>;
    using Result = std::expected<void, Stop>;

    Result check_fan() {
        marlin_server::fsm_change(Phase::fan_check);

        // A manual duty would stay for the heating and could leave the heater without air, so the test ends it
        ScopeGuard fan_to_auto = [] { buddy::chamber().set_heater_fan_pwm(pwm_auto); };
        buddy::chamber().set_heater_fan_pwm(PWM255::from_percent(100));

        const uint32_t start_ms = ticks_ms();
        while (ticks_diff(ticks_ms(), start_ms) < fan_spin_up_ms) {
            idle(true);
        }

        const auto status = htcontroller.get_status();
        if (!status.has_value()) {
            return std::unexpected(Failure::not_ready);
        }
        const uint16_t rpm = status->fan_rpm[monitored_fan];
        log_info(Selftest, "HTC fan %u rpm", rpm);
        if (rpm < fan_rpm_min || rpm > fan_rpm_max) {
            return std::unexpected(Failure::fan);
        }
        return {};
    }

    /// Shows \p phase with the chamber temperature, \p shown_target and the time left until \p step returns a result.
    /// A heater fault, a missing reading and an abort by the user end the wait as well.
    /// \param time_limit_ms only shown; \p step ends the wait when the time is over
    /// \param step called with the readings and the time since the start, returns nullopt to keep waiting
    template <typename Step>
    Result wait_for_temperatures(Phase phase, Temperature shown_target, int32_t time_limit_ms, Step step) {
        const uint32_t start_ms = ticks_ms();
        while (true) {
            if (const auto failure = blocking_failure()) {
                return std::unexpected(*failure);
            }
            const auto now = read_temperatures();
            if (!now.has_value()) {
                return std::unexpected(Failure::not_ready);
            }
            const int32_t elapsed_ms = ticks_diff(ticks_ms(), start_ms);
            if (const std::optional<Result> result = step(*now, elapsed_ms)) {
                return *result;
            }

            const HtControllerSelftestTemperatureData shown {
                .current_c = static_cast<int8_t>(std::lround(now->chamber)),
                .wanted_c = static_cast<int8_t>(std::lround(shown_target)),
                .time_left_s = static_cast<uint16_t>(std::max<int32_t>(time_limit_ms - elapsed_ms, 0) / 1000),
            };
            marlin_server::fsm_change(phase, fsm::serialize_data(shown));
            if (marlin_server::get_response_from_phase(phase) == Response::Abort) {
                return std::unexpected(Aborted {});
            }
            idle(true);
        }
    }

    /// Waits until the chamber is cool enough to start the heating
    Result cool_down() {
        const auto start = read_temperatures();
        if (!start.has_value()) {
            return std::unexpected(Failure::not_ready);
        }
        if (start->chamber <= start_temp_max) {
            return {};
        }

        // A target in the cooling range runs the enclosure fan, if the enclosure has one
        buddy::chamber().set_target_temperature(cooldown_target);

        return wait_for_temperatures(Phase::cooldown, start_temp_max, cooldown_time_limit_ms, [&](const Readings &now, int32_t elapsed_ms) -> std::optional<Result> {
            if (now.chamber <= start_temp_max) {
                log_info(Selftest, "HTC cooldown from %.1f took %d s", static_cast<double>(start->chamber), static_cast<int>(elapsed_ms / 1000));
                return Result {};
            }
            if (elapsed_ms > cooldown_time_limit_ms) {
                return Result { std::unexpected(Failure::cooldown) };
            }
            return std::nullopt;
        });
    }

    Result heat() {
        const auto start = read_temperatures();
        if (!start.has_value()) {
            return std::unexpected(Failure::not_ready);
        }

        // The safety timer would switch the bed off in the middle of the test
        buddy::SafetyTimerBlocker safety_timer_blocker;
        thermalManager.setTargetBed(bed_target_c);
        buddy::chamber().set_target_temperature(heating_target);

        return wait_for_temperatures(Phase::heating, start->chamber + chamber_rise_k, heating_time_limit_ms, [&](const Readings &now, int32_t elapsed_ms) -> std::optional<Result> {
            const Readings rise { .chamber = now.chamber - start->chamber, .outlet = now.outlet - start->outlet, .ribs = now.ribs - start->ribs };
            const bool chamber_ok = rise.chamber >= chamber_rise_k;
            const bool outlet_ok = rise.outlet >= heater_rise_k;
            const bool ribs_ok = rise.ribs >= heater_rise_k;
            const bool passed = chamber_ok && outlet_ok && ribs_ok;
            if (!passed && elapsed_ms <= heating_time_limit_ms) {
                return std::nullopt;
            }

            log_info(Selftest, "HTC heating from %.1f: %d s, rise chamber %.1f outlet %.1f ribs %.1f",
                static_cast<double>(start->chamber), static_cast<int>(elapsed_ms / 1000),
                static_cast<double>(rise.chamber), static_cast<double>(rise.outlet), static_cast<double>(rise.ribs));
            if (passed) {
                return Result {};
            }
            if (!chamber_ok && !outlet_ok && !ribs_ok) {
                return Result { std::unexpected(Failure::no_heating) };
            }
            if (!chamber_ok) {
                return Result { std::unexpected(Failure::chamber_sensor) };
            }
            // The controller orders its two sensors by reading, so the names do not tell which one is stuck
            return Result { std::unexpected(Failure::heater_sensor) };
        });
    }

    Result run_test() {
        const auto previous_chamber_target = buddy::chamber().target_temperature();
        const int16_t previous_bed_target = thermalManager.degTargetBed();
        ScopeGuard restore_targets = [=] {
            buddy::chamber().set_target_temperature(previous_chamber_target);
            thermalManager.setTargetBed(previous_bed_target);
        };

        if (const auto failure = blocking_failure()) {
            return std::unexpected(*failure);
        }
        if (const auto result = check_fan(); !result.has_value()) {
            return result;
        }
        if (const auto result = cool_down(); !result.has_value()) {
            return result;
        }

        marlin_server::fsm_change(Phase::close_enclosure);
        if (marlin_server::wait_for_response(Phase::close_enclosure) != Response::Continue) {
            return std::unexpected(Aborted {});
        }
        return heat();
    }

} // namespace

bool is_required() {
    return htcontroller.get_presence() != buddy::puppies::HtController::Presence::absent;
}

void run_wizard() {
    marlin_server::FSM_Holder holder { Phase::fan_check };

    // Failed until the test passes, so a restart in the middle of the test does not keep an older pass
    const TestResult previous_result = config_store().selftest_result_htcontroller.get();
    config_store().selftest_result_htcontroller.set(TestResult::failed);

    const Result result = run_test();
    if (result.has_value()) {
        config_store().selftest_result_htcontroller.set(TestResult::passed);
        return;
    }

    if (std::holds_alternative<Aborted>(result.error())) {
        config_store().selftest_result_htcontroller.set(previous_result);
        selftest_invocation::mark_aborted();
        return;
    }

    const Failure failure = std::get<Failure>(result.error());
    log_error(Selftest, "HTC selftest failed: %u, faults 0x%04x", static_cast<unsigned>(failure), htcontroller.fault_flags());
    marlin_server::fsm_change(Phase::failed, fsm::serialize_data(failure));
    marlin_server::wait_for_response(Phase::failed);
}

} // namespace htcontroller_selftest

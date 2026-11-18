/// @file
#include "indx_gantry_squareness.hpp"

#include <bsod/bsod.h>
#include <common/fsm_base_types.hpp>
#include <common/mapi/calibration_preamble.hpp>
#include <common/mapi/parking.hpp>
#include <config_store/store_instance.hpp>
#include <gcode/gcode.h>
#include <marlin_server.hpp>
#include <marlin_server_types/fsm/gantry_squareness_phases.hpp>
#include <metric.h>
#include <module/motion.h>
#include <module/planner.h>
#include <module/stepper/indirection.h>
#include <raii/scope_guard.hpp>
#include <selftest/selftest_invocation.hpp>
#include <test_result.hpp>
#include <tool_index.hpp>

#include <logging/log.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

LOG_COMPONENT_DEF(GantrySquareness, logging::Severity::info);

METRIC_DEF(metric_gantry_squareness, "gantry_squareness", METRIC_VALUE_CUSTOM, 0, METRIC_ENABLED);

namespace indx_gantry_squareness {

namespace {

    /// Extra travel past the back end of the Y axis so the push surely stalls, even without the fixture [mm]
    constexpr float PUSH_OVERTRAVEL_MM = 10.0f;

    /// Pushes against the fixture per stop; the first one may still be seating a loosely inserted fixture
    constexpr size_t PUSH_COUNT = 3;

    /// Largest spread of the pushes after the first one, small against the pass limit, as the median can be off
    /// by that much. The pushes repeat to a full step (~0.16 mm) - that passes, two steps do not [mm]
    constexpr float PUSH_SPREAD_LIMIT_MM = dy_limit_mm / 2;

    /// How far to back away from the fixture between the pushes, so that the push gets up to speed [mm]
    constexpr float PUSH_BACKOFF_MM = 10.0f;

    /// The fixture stops the gantry this much before the frame, which homing puts at the back end of the Y axis [mm]
    constexpr float FIXTURE_THICKNESS_MM = 14.5f;

    /// Largest gantry skew still measured. Homing stops at the end closer to the frame,
    /// so the skew moves the other end's stop at the fixture up to this much closer to the frame [mm]
    constexpr float MAX_SKEW_MM = 10.0f;
    static_assert(MAX_SKEW_MM < FIXTURE_THICKNESS_MM, "The stops with and without the fixture would overlap");

    /// How much before the fixture a push may stall. Homing references the end closer to the frame, so that end
    /// stops right at the fixture; a stop well before it is something else in the way, or a false stall [mm]
    constexpr float EARLY_STOP_MARGIN_MM = 5.0f;
    static_assert((FIXTURE_THICKNESS_MM + EARLY_STOP_MARGIN_MM) * 1000 <= std::numeric_limits<int16_t>::max(), "The skew has to fit SquarenessData");

    bool move_to_center() {
        if (!mapi::park({ .x = static_cast<float>(X_CENTER), .y = static_cast<float>(Y_CENTER) })) {
            log_error(GantrySquareness, "Moving to the center failed");
            return false;
        }
        return true;
    }

    /// Lower the bed for hand access, park the picked tool, home XY and move to the middle of the printer.
    /// Expects the fixture out - homing could stall against it.
    bool prepare() {
        const bool tool_picked = PhysicalToolIndex::currently_selected_opt().has_value();

        // Park the tool too, so that the user does not reach into the printer next to a hot nozzle
        const mapi::CalibrationPreamble preamble {
            .moving_away_position = { .z = mapi::ParkingPosition::AtLeast { .absolute = Z_HAND_ACCESS_POS } },
            .tool_policy = mapi::CalibrationPreamble::ToolPolicy::ensure_parked,
            .on_step = [](mapi::CalibrationPreamble::Step) {},
        };
        if (!preamble.run()) {
            log_error(GantrySquareness, "Preparation failed");
            return false;
        }

        // Parking leaves the head in front of the dock - get out of the dock area before homing
        if (tool_picked && !move_to_center()) {
            return false;
        }

        // Imprecise homing suffices - the reference cancels out in the difference of the two stops.
        // Both stops have to share it, so there is no homing between them.
        if (!GcodeSuite::G28_no_parser(true, true, false, { .z_raise = 0, .precise = false })) {
            log_error(GantrySquareness, "Homing failed");
            return false;
        }
        return move_to_center();
    }

    /// Push the gantry back until it stalls against the fixture
    /// @return machine Y of the stall [mm], nullopt when it did not stall
    std::optional<float> push_once() {
        const float distance_mm = Y_MAX_POS + PUSH_OVERTRAVEL_MM - current_machine_position().y;
        const bool hit = do_homing_move(Y_AXIS, distance_mm, homing_feedrate(Y_AXIS));

        // The homing move syncs the position from the stepper counters, so this is where the gantry stalled
        const float y_mm = current_machine_position().y;

        log_info(GantrySquareness, "Push: hit=%u y=%.3f", hit, static_cast<double>(y_mm));
        return hit ? std::optional { y_mm } : std::nullopt;
    }

    /// Without the fixture, the gantry stalls against the frame.
    /// Split the gap between the frame and the farthest stop at the fixture, with the largest skew.
    bool is_fixture_detected(float stop_y_mm) {
        return stop_y_mm < Y_MAX_POS - (FIXTURE_THICKNESS_MM - MAX_SKEW_MM) / 2;
    }

    bool is_stop_too_early(float stop_y_mm) {
        return stop_y_mm < Y_MAX_POS - FIXTURE_THICKNESS_MM - EARLY_STOP_MARGIN_MM;
    }

    struct Stop {
        enum class Status : uint8_t {
            measured,
            no_fixture, ///< The gantry stalled against the frame
            failed,
        };
        Status status;
        float y_mm = 0; ///< Median machine Y of the stalls, when measured [mm]
    };

    /// Push the gantry back from the middle of the printer against the fixture several times,
    /// then return to the middle. Stops pushing as soon as the fixture turns out missing.
    Stop measure_stop() {
        std::array<float, PUSH_COUNT> stops_mm;
        Stop::Status status = Stop::Status::measured;
        for (float &stop_mm : stops_mm) {
            const std::optional<float> y_mm = push_once();
            if (!y_mm.has_value()) {
                status = Stop::Status::failed;
                break;
            }
            if (is_stop_too_early(*y_mm)) {
                log_error(GantrySquareness, "The push stopped before the fixture");
                status = Stop::Status::failed;
                break;
            }
            if (!is_fixture_detected(*y_mm)) {
                status = Stop::Status::no_fixture;
                break;
            }
            stop_mm = *y_mm;

            const MachinePosXYZE pos = current_machine_position();
            line_to_machine_pos(pos.with_y(pos.y - PUSH_BACKOFF_MM), homing_feedrate(Y_AXIS));
            planner.synchronize();
        }

        if (!move_to_center()) {
            return { .status = Stop::Status::failed };
        }
        if (status != Stop::Status::measured) {
            return { .status = status };
        }

        // The first push may still be seating the fixture, the others have to agree
        const auto [min_it, max_it] = std::minmax_element(stops_mm.begin() + 1, stops_mm.end());
        const float spread_mm = *max_it - *min_it;

        std::sort(stops_mm.begin(), stops_mm.end());
        const float median_mm = stops_mm[PUSH_COUNT / 2];
        log_info(GantrySquareness, "Stop: median y=%.3f spread=%.3f", static_cast<double>(median_mm), static_cast<double>(spread_mm));

        if (spread_mm > PUSH_SPREAD_LIMIT_MM) {
            log_error(GantrySquareness, "The pushes disagree, the fixture moves");
            return { .status = Stop::Status::failed };
        }
        return { .status = Stop::Status::measured, .y_mm = median_mm };
    }

    /// Stop behind one end of the gantry
    struct SideStop {
        bool aborted = false; ///< The user aborted
        bool skipped = false; ///< The user has no fixture
        std::optional<float> y_mm = std::nullopt; ///< Machine Y of the stop [mm], nullopt when the measurement failed
    };

} // namespace

WizardResult run_wizard() {
    marlin_server::FSM_Holder holder { PhaseGantrySquareness::intro };

    // Every exit is an abort, except passing the check
    ScopeGuard abort_guard = [] { selftest_invocation::mark_aborted(); };

    if (marlin_server::wait_for_response(PhaseGantrySquareness::intro) != Response::Continue) {
        return WizardResult::aborted;
    }

    bool fixture_inserted = false;
    // Ask to remove the fixture until a push confirms it is out: left in, it would stop the next Y homing short
    // by its thickness. The push needs XY homed, which they are whenever the fixture may be in.
    const auto ensure_fixture_removed = [&fixture_inserted](bool already_asked) {
        FixturePromptData prompt;
        bool ask = !already_asked;
        while (fixture_inserted) {
            if (ask) {
                marlin_server::fsm_change(PhaseGantrySquareness::remove_fixture, fsm::serialize_data(prompt));
                marlin_server::wait_for_response(PhaseGantrySquareness::remove_fixture);
            }
            ask = true;

            if (!axes_home_level.is_homed({ X_AXIS, Y_AXIS }, AxisHomeLevel::imprecise)) {
                break;
            }
            marlin_server::fsm_change(PhaseGantrySquareness::measuring);
            const std::optional<float> y_mm = push_once();
            move_to_center();
            if (!y_mm.has_value() || !is_fixture_detected(*y_mm) || is_stop_too_early(*y_mm)) {
                break;
            }

            log_warning(GantrySquareness, "Fixture still inserted");
            prompt.still_inserted = true;
        }
        fixture_inserted = false;
    };
    ScopeGuard remove_fixture_guard = [&ensure_fixture_removed] { ensure_fixture_removed(false); };

    // Ask for the fixture behind one end of the gantry and measure the stop there.
    // While the fixture is not detected, ask again - XY stay homed, the gantry is back in the middle.
    const auto measure_side = [&fixture_inserted](PhaseGantrySquareness phase) -> SideStop {
        FixturePromptData prompt;
        while (true) {
            // Even when the user aborts, the fixture may be in already
            fixture_inserted = true;
            marlin_server::fsm_change(phase, fsm::serialize_data(prompt));
            const Response response = marlin_server::wait_for_response(phase);
            if (response == Response::Skip) {
                fixture_inserted = false;
                return { .skipped = true };
            }
            if (response != Response::Continue) {
                return { .aborted = true };
            }

            marlin_server::fsm_change(PhaseGantrySquareness::measuring);
            const Stop stop = measure_stop();
            switch (stop.status) {
            case Stop::Status::measured:
                return { .y_mm = stop.y_mm };
            case Stop::Status::failed:
                return {};
            case Stop::Status::no_fixture:
                log_warning(GantrySquareness, "Fixture not detected");
                prompt.not_detected = true;
                continue;
            }
            bsod_unreachable();
        }
    };

    bool realigned = false;
    while (true) {
        ensure_fixture_removed(false);

        marlin_server::fsm_change(PhaseGantrySquareness::preparing);
        if (prepare()) {
            const SideStop left = measure_side(PhaseGantrySquareness::insert_fixture_left);
            if (left.aborted) {
                return WizardResult::aborted;
            }
            if (left.skipped) {
                // Release the motors, so the user can check the gantry by hand
                disable_XY();

                marlin_server::fsm_change(PhaseGantrySquareness::align_gantry);
                if (marlin_server::wait_for_response(PhaseGantrySquareness::align_gantry) != Response::Continue) {
                    return WizardResult::aborted;
                }

                // A measurement that passed tells more than the check by hand
                auto &stored_result = config_store().selftest_result_gantry_squareness;
                if (stored_result.get() != TestResult::passed) {
                    stored_result.set(TestResult::skipped);
                }
                abort_guard.disarm();
                return WizardResult::skipped;
            }
            const std::optional<float> left_y_mm = left.y_mm;

            std::optional<float> right_y_mm;
            if (left_y_mm.has_value()) {
                const SideStop right = measure_side(PhaseGantrySquareness::move_fixture_right);
                if (right.aborted) {
                    return WizardResult::aborted;
                }
                right_y_mm = right.y_mm;
            }

            std::optional<float> dy_mm;
            if (left_y_mm.has_value() && right_y_mm.has_value()) {
                dy_mm = *right_y_mm - *left_y_mm;
                log_info(GantrySquareness, "left_y=%.3f right_y=%.3f dY=%.3f",
                    static_cast<double>(*left_y_mm), static_cast<double>(*right_y_mm), static_cast<double>(*dy_mm));
                metric_record_custom(&metric_gantry_squareness, " left_y=%.3f,right_y=%.3f,dy=%.3f",
                    static_cast<double>(*left_y_mm), static_cast<double>(*right_y_mm), static_cast<double>(*dy_mm));
            }

            // Store right away - don't depend on the user confirming the result screen
            const bool passed = dy_mm.has_value() && std::abs(*dy_mm) <= dy_limit_mm;
            config_store().selftest_result_gantry_squareness.set(passed ? TestResult::passed : TestResult::failed);

            if (dy_mm.has_value()) {
                const SquarenessData data { .dy_um = static_cast<int16_t>(std::lroundf(*dy_mm * 1000.f)) };
                if (passed) {
                    marlin_server::fsm_change(PhaseGantrySquareness::result_ok, fsm::serialize_data(data));
                    marlin_server::wait_for_response(PhaseGantrySquareness::result_ok);
                    // The result screen asks to remove the fixture
                    ensure_fixture_removed(true);
                    abort_guard.disarm();
                    return realigned ? WizardResult::realigned : WizardResult::passed;
                }

                marlin_server::fsm_change(PhaseGantrySquareness::result_skewed, fsm::serialize_data(data));
                if (marlin_server::wait_for_response(PhaseGantrySquareness::result_skewed) != Response::Continue) {
                    return WizardResult::aborted;
                }

                // The result screen asks to remove the fixture before continuing
                ensure_fixture_removed(true);

                // Release the motors, so the user can align the gantry by hand
                disable_XY();

                marlin_server::fsm_change(PhaseGantrySquareness::align_gantry);
                if (marlin_server::wait_for_response(PhaseGantrySquareness::align_gantry) != Response::Continue) {
                    return WizardResult::aborted;
                }

                realigned = true;
                continue;
            }
        }

        // Preparation failure lands here too (stored result untouched)
        marlin_server::fsm_change(PhaseGantrySquareness::result_failed);
        if (marlin_server::wait_for_response(PhaseGantrySquareness::result_failed) != Response::Retry) {
            return WizardResult::aborted;
        }
    }
}

} // namespace indx_gantry_squareness

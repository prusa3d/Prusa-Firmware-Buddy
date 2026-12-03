/// @file
#include "pressure_advance_calibration.hpp"

#include "pressure_advance_estimator.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <utility>

#include <Marlin/src/Marlin.h>
#include <Marlin/src/gcode/gcode.h>
#include <Marlin/src/module/motion.h>
#include <Marlin/src/module/planner.h>
#include <Marlin/src/module/temperature.h>
#include <config_store/store_instance.hpp>
#include <feature/pressure_advance/pressure_advance_config.hpp>
#include <feature/print_status_message/print_status_message_guard.hpp>
#include <feature/prusa/e-stall_detector.h>
#include <i18n.h>
#include <logging/log.hpp>
#include <mapi/motion.hpp>
#include <mapi/parking.hpp>
#include <metric.h>
#include <nozzle_cleaner.hpp>
#include <raii/scope_guard.hpp>
#include <timing.h>
#include <tool/hotend/hotend.hpp>
#include <utils/atomic_circular_queue.hpp>
#include <utils/string_builder.hpp>

#include <option/has_indx.h>
#include <option/has_pressure_advance_calibration.h>
#include <option/has_wastebin_fill_tracking.h>

#if HAS_WASTEBIN_FILL_TRACKING()
    #include <feature/wastebin_watcher/wastebin_watcher.hpp>
#endif

static_assert(HAS_PRESSURE_ADVANCE_CALIBRATION());

LOG_COMPONENT_DEF(PressureAdvanceCalib, logging::Severity::info);

// Step response measured with one pressure advance value. Its waveform error is a point of its own,
// as the two do not fit into one.
METRIC_DEF(metric_step_response, "pa_calib_step", METRIC_VALUE_CUSTOM, 0, METRIC_ENABLED);
// Calibrated pressure advance of a tool
METRIC_DEF(metric_result, "pa_calib", METRIC_VALUE_CUSTOM, 0, METRIC_ENABLED);

// The two below are enough to evaluate a measurement again outside of the printer.
// What the pattern of the step that follows is planned from, and the pressure advance it is extruded with
METRIC_DEF(metric_pattern, "pa_calib_pattern", METRIC_VALUE_CUSTOM, 0, METRIC_DISABLED);
// Each sample the step response is evaluated from, with the extruder position relative to the start of the pattern
METRIC_DEF(metric_sample, "pa_calib_sample", METRIC_VALUE_CUSTOM, 0, METRIC_DISABLED);

namespace pressure_advance_calibration {

namespace {

    /// [mm/s of filament] Slower than this the force changes too little, faster than this the nozzle might not keep up
    constexpr float min_feedrate = 1.0f;
    constexpr float max_feedrate = 8.0f;

    /// Printed pressure advance tests commonly slow down to a tenth, so that is what a result can be checked against
    constexpr float default_slow_feedrate_ratio = 0.1f;

    /// The two feedrates have to stay far enough apart for the force to tell them from each other
    constexpr float max_slow_feedrate_ratio = 0.6f;
    constexpr float min_slow_feedrate = 0.2f;

    constexpr uint8_t min_cycles = 2;
    constexpr uint8_t max_cycles = 8;

    /// Unless told how many cycles to do, each pressure advance tried gets as many as fit into this
    /// much filament [mm], but no fewer than it takes to tell the lag from its scatter
    constexpr float default_step_length = 8.0f;
    constexpr uint8_t default_min_cycles = 4;

    // The moves of a pattern are queued in one go, with nothing taking the load cell samples away while that waits
    static_assert(2 * max_cycles + 1 < BLOCK_BUFFER_SIZE);

    /// [mm] The pressure advance only applies while the head moves, so the head goes back and forth by this much
    constexpr float wiggle = 0.4f;

    /// Where on the lane of the nozzle cleaner the measurement is done, as the Y of a G750 move.
    /// The calibration of the cleaner touches its wall with the load cell from this spot of the lane,
    /// so the nozzle hangs free there.
    constexpr float default_cleaner_y = X_NOZZLE_CLEANER_WALL_TOUCH_Y - Y_NOZZLE_CLEANER_ORIGIN;
    static_assert(default_cleaner_y >= Request::min_cleaner_y + wiggle / 2 && default_cleaner_y <= Request::max_cleaner_y - wiggle / 2);

    /// [mm/s] To the measurement spot and back
    constexpr int lane_feedrate = 50;

    /// [mm of filament] Pushed through before the measurement, to get rid of what has oozed out
    constexpr float prime_length = 5.0f;

    /// [g] The force has to change at least this much between the two feedrates
    constexpr float min_force_step = 10.0f;

    /// [s] How old the force in a load cell sample is by its timestamp, which the head takes when its
    /// ADC has a conversion ready. That conversion is an average over the 3.4 ms before: at the
    /// oversampling ratio the head runs it with, the ADC filters with a sinc3 over 1024 periods of
    /// its 3 MHz modulator and then averages 8 of the results. Half of that span is the delay.
    /// What the load cell and its amplifier add to it is not known and not in here.
    constexpr float load_cell_delay = 0.0017f;
    static_assert(HAS_INDX(), "The load cell delay is the one of the INDX head");

    /// [s] How long to wait for the samples of a finished pattern to get here from the load cell
    constexpr int32_t sample_delivery_timeout_us = 300'000;

    /// [mm/s^2] The pattern is not planned for the extruder accelerating any slower than this
    constexpr float min_e_acceleration = 20.0f;

    /// How long the outcome stays on the screen before whatever comes next replaces it
    constexpr int32_t outcome_display_time_ms = 2000;

    /// The log is written out in the background, with little room for what waits for that.
    /// So the lines of a longer listing are this far apart.
    constexpr int32_t log_line_spacing_ms = 30;

    std::array<std::optional<Request>, PhysicalToolIndex::count> requests;

    /// Calibrated pressure advance of a tool. The marlin task sets it, any task may read it.
    class Result {
    public:
        std::optional<float> get() const {
            const float value = value_.load();
            return std::isnan(value) ? std::nullopt : std::optional(value);
        }

        void set(std::optional<float> value) {
            value_.store(value.value_or(NAN));
        }

    private:
        /// [s] Not a number if there is none
        std::atomic<float> value_ { NAN };
    };

    std::array<Result, PhysicalToolIndex::count> results;

    /// Hands the samples over from where the load cell is read to the marlin task
    class SampleQueue {
    public:
        /// To be called from where the load cell is read
        void push(const Sample &sample) {
            if (is_open_.load(std::memory_order_relaxed) && !queue_.enqueue(sample)) {
                overflowed_.store(true, std::memory_order_relaxed);
            }
        }

        void open() {
            Sample sample;
            while (pop(sample)) {
            }
            overflowed_ = false;
            is_open_ = true;
        }

        void close() {
            is_open_ = false;
        }

        [[nodiscard]] bool pop(Sample &sample) {
            return queue_.dequeue(sample);
        }

        /// @returns whether samples got lost because nobody was taking them out fast enough
        bool has_overflowed() const {
            return overflowed_;
        }

    private:
        // A fifth of a second of samples, the marlin task normally comes around much sooner
        AtomicCircularQueue<Sample, uint8_t, 64> queue_;
        std::atomic<bool> is_open_ = false;
        std::atomic<bool> overflowed_ = false;
    };

    SampleQueue sample_queue;

    /// How the force follows the flow in the step being measured
    ResponseCurve response_curve;

    /// @returns the slowest the extruder might accelerate during the pattern [mm/s^2]
    float e_acceleration(float slow_feedrate) {
        const auto &settings = planner.settings;
        float result = static_cast<float>(settings.max_acceleration_mm_per_s2[E_AXIS]);
        if (settings.max_filament_acceleration_mm_per_s2 > 0) {
            result = std::min(result, settings.max_filament_acceleration_mm_per_s2);
        }
        // The print acceleration is the one of the head. The extruder gets as much of it as it
        // travels more than the head, which is the least in the slow legs. Those take about
        // half a second, so the extruder travels about half of the slow feedrate in them.
        result = std::min(result, settings.acceleration * slow_feedrate * 0.5f / wiggle);
        return std::max(result, min_e_acceleration);
    }

    const char *to_string(StepResponseError error) {
        switch (error) {
        case StepResponseError::incomplete:
            return "extruder did not finish the pattern";
        case StepResponseError::unexpected_motion:
            return "extruder did not follow the pattern";
        case StepResponseError::weak_signal:
            return "force does not follow the flow";
        case StepResponseError::missing_samples:
            return "load cell samples missing";
        }
        return "";
    }

    Failure to_failure(StepResponseError error) {
        switch (error) {
        case StepResponseError::incomplete:
        case StepResponseError::unexpected_motion:
            return Failure::extruder_off_pattern;
        case StepResponseError::weak_signal:
            return Failure::weak_force;
        case StepResponseError::missing_samples:
            return Failure::samples_lost;
        }
        return Failure::samples_lost;
    }

    const char *to_string(SearchError error) {
        switch (error) {
        case SearchError::not_enough_data:
            return "not enough step responses";
        case SearchError::inconsistent:
            return "lag does not follow the pressure advance";
        case SearchError::noisy:
            return "step responses do not agree";
        case SearchError::out_of_range:
            return "out of range";
        }
        return "";
    }

    Failure to_failure(SearchError error) {
        switch (error) {
        case SearchError::not_enough_data:
        case SearchError::inconsistent:
            return Failure::inconsistent;
        case SearchError::noisy:
            return Failure::noisy;
        case SearchError::out_of_range:
            return Failure::out_of_range;
        }
        return Failure::inconsistent;
    }

    void wait_for_log() {
        const uint32_t start_ms = ticks_ms();
        while (ticks_diff(ticks_ms(), start_ms) < log_line_spacing_ms && !planner.draining()) {
            idle(true);
        }
    }

    /// Logs how the force follows the flow changes of the step just measured, in thousandths of the
    /// way from the force before a flow change to the settled one
    void log_response_curve(float pressure_advance) {
        static constexpr size_t points_per_line = 15;

        for (const auto direction : { ResponseCurve::Direction::rising, ResponseCurve::Direction::falling }) {
            for (size_t first = 0; first < ResponseCurve::size; first += points_per_line) {
                ArrayStringBuilder<points_per_line * 6 + 1> points;
                bool is_empty = true;
                for (size_t i = first; i < std::min(first + points_per_line, ResponseCurve::size); i++) {
                    if (const auto value = response_curve.at(direction, i)) {
                        points.append_printf(" %i", static_cast<int>(std::lround(std::clamp(*value, -9.0f, 9.0f) * 1000)));
                        is_empty = false;
                    } else {
                        points.append_string(" -");
                    }
                }
                if (is_empty) {
                    continue;
                }
                log_info(PressureAdvanceCalib, "K=%.4f %s %i ms:%s", static_cast<double>(pressure_advance),
                    direction == ResponseCurve::Direction::rising ? "up" : "down",
                    static_cast<int>(std::lround((ResponseCurve::begin + first * ResponseCurve::resolution) * 1000)), points.str());
                wait_for_log();
            }
        }
    }

    /// Moves the nozzle along the lane of the nozzle cleaner, to a Y in the coordinates of its sequences
    void move_along_cleaner_lane(float y) {
        std::array<char, 32> gcode;
        snprintf(gcode.data(), gcode.size(), "G750 Y%.2f F%i", static_cast<double>(y), lane_feedrate);
        GcodeSuite::process_subcommands_now(gcode.data());
    }

    /// Extrudes the pattern with the given pressure advance and evaluates how the force responds.
    /// The head goes back and forth around center_y meanwhile.
    std::expected<StepResponse, Failure> measure_step_response(const Pattern &pattern, float pressure_advance, float smooth_time, float center_y, bool log_curve) {
        planner.synchronize();
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }
        pressure_advance::set_axis_e_config({ .pressure_advance = pressure_advance, .smooth_time = smooth_time });

        const float e_start = planner.get_axis_position_mm(E_AXIS);
        response_curve.clear();
        StepResponseAnalyzer analyzer({
            .pattern = pattern,
            .e_start = e_start,
            .pressure_advance = pressure_advance,
            .min_force_step = min_force_step,
            .force_delay = load_cell_delay,
            .curve = &response_curve,
        });
        const auto analyze_sample = [&](const Sample &sample) {
            analyzer.process(sample);
            if (std::isfinite(sample.e_position) && metric_record_is_due(&metric_sample)) {
                metric_record_custom_at_time(&metric_sample, sample.time_us, " f=%.1f,e=%.4f",
                    static_cast<double>(sample.force), static_cast<double>(sample.e_position - e_start));
            }
        };
        const auto analyze_samples = [&] {
            Sample sample;
            while (sample_queue.pop(sample)) {
                analyze_sample(sample);
            }
        };

        sample_queue.open();
        ScopeGuard close_queue = [] {
            sample_queue.close();
        };

        // The analyzer needs to see the extruder at rest first. And there is no point in extruding
        // anything if the load cell is not being read.
        {
            const uint32_t open_us = ticks_us();
            Sample sample;
            while (!sample_queue.pop(sample)) {
                if (planner.draining()) {
                    return std::unexpected(Failure::aborted);
                }
                if (ticks_diff(ticks_us(), open_us) > sample_delivery_timeout_us) {
                    log_error(PressureAdvanceCalib, "No load cell samples");
                    return std::unexpected(Failure::no_samples);
                }
                idle(true);
            }
            analyze_sample(sample);
        }

        MachinePosXYZE target = current_machine_position();
        for (uint8_t leg = 0; leg < pattern.leg_count(); leg++) {
            const float length = pattern.leg_length(leg);
            const float next_y = center_y + (target.y < center_y ? wiggle : -wiggle) / 2;
            const float distance = std::abs(next_y - target.y);
            target.y = next_y;
            target.e += length;

            // The feedrate of a move is the one of the head
            line_to_machine_pos(target, pattern.leg_feedrate(leg) * distance / length, { .ignore_e_factor = true });
            analyze_samples();
        }

        while (planner.processing() && !planner.draining()) {
            idle(true);
            analyze_samples();
        }
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }

        const uint32_t motion_end_us = ticks_us();
        while (!analyzer.is_finished() && ticks_diff(ticks_us(), motion_end_us) < sample_delivery_timeout_us) {
            idle(true);
            analyze_samples();
        }

        if (sample_queue.has_overflowed()) {
            log_warning(PressureAdvanceCalib, "Load cell samples lost");
        }

        // What the force did tells the most when it did not do what it should have
        if (log_curve) {
            log_response_curve(pressure_advance);
        }

        const auto response = analyzer.result();
        if (!response) {
            log_error(PressureAdvanceCalib, "K=%.4f: %s", static_cast<double>(pressure_advance), to_string(response.error()));
            return std::unexpected(to_failure(response.error()));
        }

        log_info(PressureAdvanceCalib, "K=%.4f: lag %.4f s (up %.4f, down %.4f, +-%.4f), force %.1f g, step %.1f g, %u changes",
            static_cast<double>(pressure_advance), static_cast<double>(response->lag), static_cast<double>(response->rising_lag),
            static_cast<double>(response->falling_lag), static_cast<double>(response->lag_deviation),
            static_cast<double>(response->slow_force), static_cast<double>(response->force_step), response->transitions);
        metric_record_custom(&metric_step_response, " k=%.4f,lag=%.4f,dev=%.3f,f=%.0f,n=%ui",
            static_cast<double>(pressure_advance), static_cast<double>(response->lag), static_cast<double>(response->lag_deviation),
            static_cast<double>(response->force_step), response->transitions);

        // The calibration goes by the lag. The waveform error judges the same pressure advance by another
        // measure, to tell whether the two agree on where the best one is.
        if (const auto waveform_error = response_curve.waveform_error()) {
            log_info(PressureAdvanceCalib, "K=%.4f: waveform error %.3f", static_cast<double>(pressure_advance), static_cast<double>(*waveform_error));
            metric_record_custom(&metric_step_response, " k=%.4f,err=%.3f", static_cast<double>(pressure_advance), static_cast<double>(*waveform_error));
        }
        return *response;
    }

    /// Calibrates the pressure advance of the picked tool with its nozzle at the purge position
    std::expected<float, Failure> calibrate(PhysicalToolIndex tool, const Request &request, PrintStatusMessageGuard &status) {
        if (PhysicalToolIndex::currently_selected_opt() != tool) {
            return std::unexpected(Failure::not_ready);
        }

        const float fast_feedrate = std::clamp(request.feedrate, min_feedrate, max_feedrate);
        const float slow_feedrate = std::clamp(request.slow_feedrate.value_or(fast_feedrate * default_slow_feedrate_ratio), min_slow_feedrate, fast_feedrate * max_slow_feedrate_ratio);
        const float cleaner_y = std::clamp(request.cleaner_y.value_or(default_cleaner_y), Request::min_cleaner_y + wiggle / 2, Request::max_cleaner_y - wiggle / 2);
        PressureAdvanceSearch search({
            .max_pressure_advance = Request::max_pressure_advance,
            .steps = request.steps,
        });

        uint8_t step = 0;
        const auto report_progress = [&] {
            status.update<PrintStatusMessage::Type::pressure_advance_calibrating>({
                .progress = { .current = static_cast<float>(step), .target = static_cast<float>(search.step_count()) },
                .tool = tool.to_raw(),
            });
        };
        report_progress();

        Hotend::for_tool(tool).set_nozzle_target_temp(request.nozzle_temperature);
        if (!thermalManager.wait_for_hotend(tool, { .no_wait_for_cooling = false }) || planner.draining()) {
            return std::unexpected(Failure::aborted);
        }
        if (thermalManager.tooColdToExtrude(tool)) {
            return std::unexpected(Failure::not_ready);
        }
        report_progress();

        // The pattern would look like a clogged nozzle clearing itself over and over
        BlockEStallDetection estall_blocker;

        const pressure_advance::Config original_config = pressure_advance::get_axis_e_config();
        ScopeGuard restore_config = [&] {
            // Unlike synchronize(), this also waits for the moves of a stopped print to be thrown away
            planner.wait_for_motion_finish();
            pressure_advance::set_axis_e_config(original_config);
        };

        // Out of the silicone V-groove the purge position is in, and back there afterwards
        const MachinePosXYZE start = current_machine_position();
        ScopeGuard return_to_start = [&] {
            // The moves of a stopped print get thrown away. Planning one would only have the
            // firmware believe the head is where it is not.
            if (planner.draining()) {
                return;
            }
            MachinePosXYZE position = current_machine_position();
            position.y = start.y;
            line_to_machine_pos(position, static_cast<float>(lane_feedrate));
            planner.synchronize();
        };
        move_along_cleaner_lane(cleaner_y);
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }

#if HAS_WASTEBIN_FILL_TRACKING()
        // All that gets extruded from here on ends up in the wastebin, as a strand and not as the blob the bin counts
        const float e_before = planner.get_axis_position_mm(E_AXIS);
        ScopeGuard account_extruded = [&] {
            WastebinWatcher::instance().account_extruded_filament(planner.get_axis_position_mm(E_AXIS) - e_before);
        };
#endif

        // The first extrusion also takes back the retraction the tool has been parked with
        mapi::extruder_move(prime_length, fast_feedrate);

        const MachinePosXYZE origin = current_machine_position();

        PatternParams pattern_params {
            .slow_feedrate = slow_feedrate,
            .fast_feedrate = fast_feedrate,
            .acceleration = e_acceleration(slow_feedrate),
            .smooth_time = original_config.smooth_time,
            .cycles = 0,
        };
        pattern_params.cycles = request.cycles
            ? std::clamp(*request.cycles, min_cycles, max_cycles)
            : plan_cycles(pattern_params, default_step_length, default_min_cycles, max_cycles);
        const Pattern pattern = plan_pattern(pattern_params);
        log_info(PressureAdvanceCalib, "T%u: %i C, %.2f/%.2f mm/s, %u cycles, %.1f mm of filament per step, at Y%.1f of the cleaner",
            tool.to_raw(), request.nozzle_temperature, static_cast<double>(slow_feedrate), static_cast<double>(fast_feedrate),
            pattern.cycles, static_cast<double>(pattern.total_length()), static_cast<double>(cleaner_y));

        const auto next_pressure_advance = [&]() -> std::optional<float> {
            if (!request.scan) {
                return search.next();
            }
            if (step >= search.step_count()) {
                return std::nullopt;
            }
            const float first = std::clamp(request.scan->first, 0.0f, Request::max_pressure_advance);
            const float last = std::clamp(request.scan->last, 0.0f, Request::max_pressure_advance);
            return first + (last - first) * step / (search.step_count() - 1);
        };

        while (const auto pressure_advance = next_pressure_advance()) {
            metric_record_custom(&metric_pattern, " k=%.4f,s=%.3f,f=%.3f,a=%.0f,w=%.3f,c=%ui",
                static_cast<double>(*pressure_advance), static_cast<double>(pattern_params.slow_feedrate), static_cast<double>(pattern_params.fast_feedrate),
                static_cast<double>(pattern_params.acceleration), static_cast<double>(pattern_params.smooth_time), pattern_params.cycles);

            const auto response = measure_step_response(pattern, *pressure_advance, original_config.smooth_time, origin.y, request.log_response_curves);
            if (!response) {
                return std::unexpected(response.error());
            }
            search.add(*pressure_advance, response->lag);
            step++;
            report_progress();
        }

        if (const auto line = search.fit()) {
            log_info(PressureAdvanceCalib, "T%u: lag %.4f s without pressure advance, %.3f s less per second of it, +-%.4f s",
                tool.to_raw(), static_cast<double>(line->lag_at_zero), static_cast<double>(-line->slope), static_cast<double>(line->residual));
        }

        const auto result = search.result();
        if (!result) {
            log_error(PressureAdvanceCalib, "T%u: %s", tool.to_raw(), to_string(result.error()));
            return std::unexpected(to_failure(result.error()));
        }
        return *result;
    }

    std::expected<float, Failure> calibrate_and_store(PhysicalToolIndex tool, const Request &request) {
        PrintStatusMessageGuard status;

        const auto result = calibrate(tool, request, status);
        results[tool.to_raw()].set(result ? std::optional(*result) : std::nullopt);

        if (result) {
            log_info(PressureAdvanceCalib, "T%u: pressure advance %.4f", tool.to_raw(), static_cast<double>(*result));
            metric_record_custom(&metric_result, ",tool=%u k=%.4f", tool.to_raw(), static_cast<double>(*result));
            status.update<PrintStatusMessage::Type::pressure_advance_calibrated>({ .progress = { .current = *result }, .tool = tool.to_raw() });

        } else if (result.error() == Failure::aborted) {
            return result;

        } else {
            // The message has nowhere else to carry what went wrong
            status.update<PrintStatusMessage::Type::pressure_advance_calibration_failed>({
                .progress = { .current = static_cast<float>(std::to_underlying(result.error())) },
                .tool = tool.to_raw(),
            });
        }

        const uint32_t shown_ms = ticks_ms();
        while (ticks_diff(ticks_ms(), shown_ms) < outcome_display_time_ms && !planner.draining()) {
            idle(true);
        }
        return result;
    }

} // namespace

const char *to_string(Failure failure) {
    switch (failure) {
    case Failure::not_ready:
        return N_("printer not ready");
    case Failure::aborted:
        return N_("aborted");
    case Failure::no_samples:
        return N_("no load cell data");
    case Failure::samples_lost:
        return N_("load cell data lost");
    case Failure::extruder_off_pattern:
        return N_("extruder off its pattern");
    case Failure::weak_force:
        return N_("force does not follow the flow");
    case Failure::inconsistent:
        return N_("inconsistent force");
    case Failure::noisy:
        return N_("measurements disagree");
    case Failure::out_of_range:
        return N_("out of range");
    case Failure::_cnt:
        break;
    }
    return "";
}

bool is_enabled() {
    return config_store().pressure_advance_calibration.get();
}

void request(PhysicalToolIndex tool, const Request &request) {
    requests[tool.to_raw()] = request;
}

void run_requested(PhysicalToolIndex tool) {
    const auto request = std::exchange(requests[tool.to_raw()], std::nullopt);
    if (request && is_enabled()) {
        // A failure is not worth stopping the print for, it carries on with the pressure advance of the slicer
        (void)calibrate_and_store(tool, *request);
    }
}

std::expected<float, Failure> run_now(const Request &request) {
    const auto tool = PhysicalToolIndex::currently_selected_opt();
    if (!tool || !axes_home_level.is_homed(X_AXIS, AxisHomeLevel::imprecise) || !axes_home_level.is_homed(Y_AXIS, AxisHomeLevel::imprecise)) {
        return std::unexpected(Failure::not_ready);
    }

    Hotend &hotend = Hotend::for_tool(*tool);
    const auto original_target_temp = hotend.nozzle_target_temp();
    ScopeGuard restore_target_temp = [&] {
        hotend.set_nozzle_target_temp(original_target_temp);
    };

    mapi::park(mapi::get_parking_position(mapi::ParkPosition::nozzle_cleaner_approach));

    // Ends with the nozzle at the purge position
    if (!nozzle_cleaner::load_and_execute(nozzle_cleaner::Sequence::eject_blob)) {
        return std::unexpected(Failure::aborted);
    }

    const auto result = calibrate_and_store(*tool, request);

    // Gets rid of the blob, retracts and wipes the nozzle
    if (!nozzle_cleaner::load_and_execute(nozzle_cleaner::Sequence::purge_clean)) {
        return std::unexpected(Failure::aborted);
    }
    mapi::park(mapi::get_parking_position(mapi::ParkPosition::nozzle_cleaner_exit));

    return result;
}

std::optional<float> result(PhysicalToolIndex tool) {
    return results[tool.to_raw()].get();
}

bool apply() {
    const auto tool = PhysicalToolIndex::currently_selected_opt();
    if (!tool || !is_enabled()) {
        return false;
    }
    const auto pressure_advance = result(*tool);
    if (!pressure_advance) {
        return false;
    }

    pressure_advance::Config config = pressure_advance::get_axis_e_config();
    if (config.pressure_advance != *pressure_advance) {
        config.pressure_advance = *pressure_advance;
        planner.synchronize();
        if (!planner.draining()) {
            pressure_advance::set_axis_e_config(config);
        }
    }
    return true;
}

void reset() {
    requests.fill(std::nullopt);
    for (Result &result : results) {
        result.set(std::nullopt);
    }
}

void process_sample(uint32_t time_us, float force, float e_position) {
    sample_queue.push({ .time_us = time_us, .force = force, .e_position = e_position });
}

} // namespace pressure_advance_calibration

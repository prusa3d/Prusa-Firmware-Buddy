/// @file
#include "control_task.hpp"

#include "config.hpp"
#include "hal.hpp"
#include "hal_adc.hpp"
#include "hal_fan.hpp"
#include "hal_heater.hpp"
#include "hal_safety.hpp"
#include "modbus.hpp"
#include "timing.h"

#include <FreeRTOS.h>
#include <task.h>

#include <algorithm>
#include <cinttypes>
#include <control/chamber_estimate.hpp>
#include <control/current_sensor.hpp>
#include <control/dead_man.hpp>
#include <control/fan_monitor.hpp>
#include <control/heater_limiter.hpp>
#include <control/heater_monitor.hpp>
#include <control/piecewise_linear.hpp>
#include <control/reference_monitor.hpp>
#include <control/regulator.hpp>
#include <control/self_test.hpp>
#include <control/sensor_report.hpp>
#include <control/thermistor.hpp>
#include <device/peripherals.hpp>
#include <htcontroller/modbus.hpp>
#include <iterator>
#include <logging/log.hpp>
#include <optional>
#include <puppy_shared/watchdog.hpp>
#include <safety/redundant.hpp>
#include <utils/timing/latching_debouncer.hpp>

LOG_COMPONENT_REF(HTController);

namespace htcontroller::control_task {

namespace {

    using namespace htcontroller::config;
    namespace mb = ::htcontroller::modbus;

    // -- Acquisition -----------------------------------------------------------------------------------------------
    // The current channel appears four times, INTERLEAVED between the slow ones, so its conversions spread across a
    // whole PWM period instead of bunching at one phase. The thermistors take the longest sampling time the part
    // offers because their source impedance reaches ~7 k; VREFINT needs >= 4 us and gets more.
    constexpr hal::AdcScanner::Slot adc_slots[] = {
        { A_HEATER_CURRENT_ADC, ADC_SAMPLINGTIME_COMMON_1 },
        { A_NTC_HEATER_ADC, ADC_SAMPLINGTIME_COMMON_2 },
        { A_HEATER_CURRENT_ADC, ADC_SAMPLINGTIME_COMMON_1 },
        { A_NTC_CHAMBER_ADC, ADC_SAMPLINGTIME_COMMON_2 },
        { A_HEATER_CURRENT_ADC, ADC_SAMPLINGTIME_COMMON_1 },
        { A_NTC_AMBIENT_ADC, ADC_SAMPLINGTIME_COMMON_2 },
        { A_HEATER_CURRENT_ADC, ADC_SAMPLINGTIME_COMMON_1 },
        { ADC_CHANNEL_VREFINT, ADC_SAMPLINGTIME_COMMON_2 },
    };
    constexpr uint8_t adc_slot_count = std::size(adc_slots);
    constexpr uint8_t adc_vrefint_slot = adc_slot_count - 1;

    /// The first slot carrying a channel; adc_slot_count when nobody scans it, which the asserts below turn into a
    /// compile error instead of a reading borrowed from another slot.
    consteval uint8_t slot_of(uint32_t adc_channel) {
        for (uint8_t i = 0; i < adc_slot_count; ++i) {
            if (adc_slots[i].adc_channel == adc_channel) {
                return i;
            }
        }
        return adc_slot_count;
    }
    constexpr uint8_t slot_current = slot_of(A_HEATER_CURRENT_ADC);
    constexpr uint8_t slot_heater_ribs = slot_of(A_NTC_HEATER_ADC);
    constexpr uint8_t slot_heater_outlet = slot_of(A_NTC_CHAMBER_ADC);
    constexpr uint8_t slot_chamber = slot_of(A_NTC_AMBIENT_ADC);
    static_assert(slot_current < adc_slot_count && slot_heater_ribs < adc_slot_count && slot_heater_outlet < adc_slot_count
            && slot_chamber < adc_slot_count,
        "every sensor channel must be in the slot list");

    constexpr hal::AdcScanner::Config adc_config {
        .slots = adc_slots,
        .slot_count = adc_slot_count,
        .sampling_common_1 = ADC_SAMPLETIME_79CYCLES_5,
        .sampling_common_2 = ADC_SAMPLETIME_160CYCLES_5,
        .trigger_timer = &hal::peripherals::htim6,
        .sample_rate_hz = adc_sample_rate_hz,
        .vrefint_cal_mv = vrefint_cal_mv,
        .vrefint_slot = adc_vrefint_slot,
    };

    // The sensors and regulators are constant-initialised: laid out by the linker, no constructor runs at boot, which
    // constinit enforces. The heater and the fans cannot be: the HAL's GPIO port pointers are casts of integers.
    uint16_t adc_buffer[adc_dma_scans * adc_slot_count];
    constinit hal::AdcScanner adc(adc_buffer, adc_dma_scans, adc_config);

    // -- Sensors ---------------------------------------------------------------------------------------------------
    constexpr NtcConfig ntc_heater_ribs { .r25_ohm = ntc_r25_ohm, .beta_k = ntc_beta_k, .pullup_ohm = ntc_pullup_heater_ribs_ohm };
    constexpr NtcConfig ntc_heater_outlet { .r25_ohm = ntc_r25_ohm, .beta_k = ntc_beta_k, .pullup_ohm = ntc_pullup_heater_outlet_ohm };
    constexpr NtcConfig ntc_chamber { .r25_ohm = ntc_r25_ohm, .beta_k = ntc_beta_k, .pullup_ohm = ntc_pullup_chamber_ohm };

    constinit Thermistor therm_chamber("CHAMBER", adc.channel_raw_ptr(slot_chamber), ntc_chamber);
    // The two heater channels, named by the layout. The readings decide which sensor sits on each, see heater_pair().
    constinit Thermistor therm_outlet_channel("OUTLET_CH", adc.channel_raw_ptr(slot_heater_outlet), ntc_heater_outlet);
    constinit Thermistor therm_ribs_channel("RIBS_CH", adc.channel_raw_ptr(slot_heater_ribs), ntc_heater_ribs);
    // Same order as Snapshot::temps_milli_c. constexpr: the addresses are constant expressions, so the table lives in
    // flash rather than as three pointers in RAM
    constexpr std::array<Thermistor *, Snapshot::temperature_count> thermistors { &therm_chamber, &therm_outlet_channel, &therm_ribs_channel };

    struct HeaterPair {
        std::optional<int32_t> outlet; ///< the air leaving the heater: the lower reading
        std::optional<int32_t> ribs; ///< the element ribs: the higher reading
    };

    /// The heater sensors ordered by reading: the ribs heat the outlet air, so they never read lower. With one sensor
    /// missing, the other takes both roles. The heater is off then, so the pair only serves the report and the fan
    /// afterrun.
    HeaterPair heater_pair() {
        const auto a = therm_outlet_channel.milli_celsius();
        const auto b = therm_ribs_channel.milli_celsius();
        if (!a) {
            return { b, b };
        }
        if (!b) {
            return { a, a };
        }
        return *a <= *b ? HeaterPair { a, b } : HeaterPair { b, a };
    }

    constexpr ShuntConfig shunt_config { .uv_per_a = shunt_uv_per_a, .rail_mv = rail_mv, .rezero_settle_windows = current_rezero_settle_windows };
    constinit CurrentSensor current(adc.channel_raw_ptr(slot_current), adc.channel_min_ptr(slot_current),
        adc.channel_max_ptr(slot_current), adc.vdda_mv_ptr(), shunt_config);

    // -- Actuators -------------------------------------------------------------------------------------------------
    constexpr hal::Heater::Config heater_config { .fault_reset_pulse_ms = fault_reset_pulse_ms, .rail_settle_ms = rail_settle_ms };
    /// Built from constants on every call, so check_bindings() can compare the heater with a fresh copy
    hal::Heater make_heater() {
        return hal::Heater(
            hal::PwmOutput(&hal::peripherals::htim1, hal::heater::pwm_channel, D_HEATER_PWM_GPIO_Port, D_HEATER_PWM_Pin, hal::heater::pwm_af, hal::heater::pwm_polarity),
            hal::GPIOPin(D_ENABLE_GPIO_Port, D_ENABLE_Pin, hal::GPIOPin::Active::high),
            hal::GPIOPin(D_FAULT_GPIO_Port, D_FAULT_Pin, hal::GPIOPin::Active::low),
            hal::GPIOPin(D_RS_RESET_GPIO_Port, D_RS_RESET_Pin, hal::GPIOPin::Active::low),
            heater_config);
    }
    hal::Heater heater = make_heater();

    // TIM_OCPOLARITY_LOW: the drive stage inverts, so this is what makes a commanded per-mille the fan's real duty.
    std::array<hal::Fan, mb::fan_count> fans { {
        hal::Fan(hal::PwmOutput(&hal::peripherals::htim3, TIM_CHANNEL_1, FAN_HEATER_0_PWM_GPIO_Port, FAN_HEATER_0_PWM_Pin, GPIO_AF1_TIM3, TIM_OCPOLARITY_LOW),
            hal::GPIOPin(FAN_HEATER_0_ENABLE_GPIO_Port, FAN_HEATER_0_ENABLE_Pin, hal::GPIOPin::Active::high), hal::fan::tachometer(0)),
        hal::Fan(hal::PwmOutput(&hal::peripherals::htim3, TIM_CHANNEL_2, FAN_HEATER_1_PWM_GPIO_Port, FAN_HEATER_1_PWM_Pin, GPIO_AF1_TIM3, TIM_OCPOLARITY_LOW),
            hal::GPIOPin(FAN_HEATER_1_ENABLE_GPIO_Port, FAN_HEATER_1_ENABLE_Pin, hal::GPIOPin::Active::high), hal::fan::tachometer(1)),
    } };

    // -- Regulation ------------------------------------------------------------------------------------------------
    constexpr HeaterLimiter::Config limiter_config {
        .budget_mw = budget_mw,
        .worst_case_mw = worst_case_mw,
        .slew = limiter_slew_per_window,
        .gain_num = limiter_gain_num,
        .gain_den = limiter_gain_den,
        .hard_cut_pct = limiter_hard_cut_pct,
        .load_present_mw = limiter_load_present_mw,
    };
    constinit HeaterLimiter limiter(limiter_config);

    constexpr HeaterMonitor::Config monitor_config {
        .no_load_min_duty_permille = no_load_min_duty_permille,
        .load_present_mw = limiter_load_present_mw,
        .no_load_hold_ms = no_load_hold_ms,
        .stuck_rail_ma = stuck_rail_ma,
        .stuck_hold_ms = stuck_hold_ms,
        .no_rise_min_power_mw = no_rise_min_power_mw,
        .no_rise_min_milli_k = no_rise_min_milli_k,
        .no_rise_hold_ms = no_rise_hold_ms,
        .retry_ms = plausibility_retry_ms,
    };
    constinit HeaterMonitor monitor(monitor_config); // the faults the trips cannot see

    constexpr SelfTest::Config self_test_config {
        .duty_permille = self_test_duty_permille,
        .settle_windows = self_test_settle_windows,
        .measure_windows = self_test_measure_windows,
        .step_timeout_windows = self_test_step_timeout_windows,
        .off_max_ma = self_test_off_max_ma,
        .on_min_ma = self_test_on_min_ma,
        .on_max_ma = self_test_on_max_ma,
        .peak_max_ma = fw_trip_ma,
    };
    constinit SelfTest self_test(self_test_config); // the power switches, once at start-up
    safety::Redundant<bool> self_test_done_store; ///< the test's end, read through self_test_done()
    bool self_test_waits = false; ///< the test is held at its first step, for the log

    constexpr FanMonitor::Config fan_monitor_config {
        .self_start_permille = fan_self_start_permille,
        .min_rpm = fan_min_rpm,
        .spinup_ms = fan_spinup_ms,
        .hold_ms = fan_fault_hold_ms,
    };
    constinit FanMonitor element_fan_monitor(fan_monitor_config);

    constexpr ReferenceMonitor::Config reference_config {
        .vdda_min_mv = vdda_min_mv,
        .vdda_max_mv = vdda_max_mv,
        .restart_hold_ms = adc_restart_hold_ms,
    };
    constinit ReferenceMonitor reference_monitor(reference_config); // whether the ADC can be trusted at all
    constexpr SensorReport::Config sensor_report_config {
        .raise_ms = sensor_report_raise_ms,
        .hold_ms = sensor_report_hold_ms,
    };
    constinit SensorReport sensor_report(sensor_report_config); // what the master is told about bad thermistors

    constexpr Regulator::Config regulator_config {
        .setpoint_max_milli_c = chamber_target_max_milli_c,
        .band_milli_k = reg_band_milli_k,
        .period_ms = reg_period_ms,
        .ti_ms = reg_ti_ms,
    };
    constinit Regulator regulator(regulator_config); // holds the chamber air at the master's target

    // Caps the chamber regulator by the outlet air: the heater runs at the smaller of the two outputs
    constexpr Regulator::Config outlet_limiter_config {
        .setpoint_max_milli_c = outlet_setpoint_milli_c,
        .band_milli_k = outlet_band_milli_k,
        .period_ms = reg_period_ms,
        .ti_ms = outlet_ti_ms,
    };
    constinit Regulator outlet_limiter(outlet_limiter_config);
    // Tracking pairs the two outputs of one tick, so both must tick together
    static_assert(outlet_limiter_config.period_ms == regulator_config.period_ms);

    // -- Loop state ------------------------------------------------------------------------------------------------
    // SAFETY MAP: how each piece of this loop's state survives a flipped bit. The techniques and the reactions are
    // explained in safety/redundant.hpp. This is the inventory for this target.
    //  - Eliminated: the regulators' setpoints (a parameter of every tick), the limiter's budget (a constant of its
    //    configuration), the rail enable mirror (the pin is read back), the previous target (the edges come from the
    //    master's target against the regulators' state), the thermistor table (constexpr, in flash).
    //  - Re-asserted every window: the heater compare register (set_duty), the rail enable and the latch reset pins
    //    (both directions), the regulators' enable (restarted or stopped when it disagrees with the master's
    //    target), the master's command itself (rewritten by xlBuddy every 250 ms).
    //  - Bounded: the master's silence (a saturating window count, control/dead_man.hpp), the regulators' tick
    //    deadline (at most one period either side of now), the window pass count (a corrupted count only brings the
    //    next window forward, and the watchdog is kicked only behind a window).
    //  - Stored redundantly, with the reaction at the accessor: the latched faults (faults(): the union of both
    //    copies), the current baseline (CurrentSensor: dropped and measured again), the limiter's ceiling
    //    (HeaterLimiter: re-armed to the soft start).
    //  - Locked or verified in hardware: the heater timer and pins (hal_safety.hpp, the verification gates the
    //    watchdog kick).
    //  - Tested once at start-up: the power switches (control/self_test.hpp, a failure latches). The test's end is
    //    stored redundantly and one way (self_test_done()). An end without a pass latches the failure.
    //  - Reset on detection: the pointers the sensors were built with, the ADC scanner's buffer and peripherals, the
    //    configuration the sensors, regulators, limiter, monitors, sensor report and heater hold, and the heater's
    //    timer channel and pins (check_bindings()).
    //  - Not covered on purpose: the hold timers (a flip only moves a report by its hold time), the rail's up time
    //    (a flip either lets one window load the bank early or holds the heater until the next rail start), the
    //    snapshot (reporting only), the ADC accumulators (one window long), FreeRTOS and the stacks (a corrupt word
    //    there ends in a fault handler and a reset).
    //
    // The chamber temperature: the CHAMBER thermistor plus a share of the bed's rise over it, the share set by the
    // bed Z position; both come from the master's last command. Without a bed reading the chamber is the thermistor.
    int32_t chamber_gain_permille = piecewise_linear(chamber_z_gain_knots, 0);
    std::optional<int32_t> bed_milli_c;
    int32_t chamber_offset_milli_c = 0;
    int32_t chamber_milli_c = 0;
    constinit DeadMan dead_man; ///< the master's silence, in windows
    uint32_t next_temp_log_ms = 0;
    uint32_t empty_windows = 0;

    // The heater cut-offs. Until reset: over-temperature, over-current, the hardware latch, the monitor faults, a fan
    // fault and a failed power switch test. Clearing by themselves: a missing sensor, a silent master, a hot outlet,
    // an untrustworthy ADC. A stuck heater and a failed switch test also switch the 24 V rail off, fans included.
    safety::Redundant<uint16_t> latched_faults_store; ///< mb::fault_* bits that hold until reset, read through faults()
    HeaterPair heater_temps {}; ///< this window's heater readings, by role
    bool outlet_hot = false; ///< the outlet air limit hold, with hysteresis
    bool sensors_swapped = false; ///< the heater sensors sit on each other's connector, latched for reporting
    utils::LatchingDebouncer swap_hold;
    uint16_t retry_faults = 0; ///< the self-clearing heater plausibility faults, see plausibility_retry_ms
    std::array<uint16_t, mb::fan_count> afterrun_permille {}; ///< the duty each fan keeps after a stop, 0 = no afterrun
    bool was_cut = false;

    Snapshot snapshot {};

    /// Heater off, rail off, one log line, reset. The reaction for a corruption nothing can repair: the bootloader
    /// holds the board until the master restarts it, and the master then re-sends its target.
    [[noreturn]] void fail_safe(const char *reason) {
        // Through a fresh copy: the heater's own binding may be the corrupted one
        hal::Heater off = make_heater();
        off.set_duty(0);
        off.set_enable(false);
        log_error(HTController, "Fail-safe: %s, resetting", reason);
        hal::reset_after_log();
    }

    /// Compares every pointer this loop was built with, every configuration copy its objects hold, and the heater's
    /// timer channel and pins with their source: a constant in flash. A flipped bit in a pointer makes the loop read a wrong value for ever.
    /// One in a configuration copy changes a constant, for example a trip threshold. Nothing can repair a pointer, so
    /// this is the one check that resets.
    void check_bindings() {
        const bool bound = adc.config() == adc_config && adc.bound_to(adc_buffer, adc_dma_scans)
            && therm_chamber.source() == adc.channel_raw_ptr(slot_chamber) && therm_chamber.config() == ntc_chamber
            && therm_outlet_channel.source() == adc.channel_raw_ptr(slot_heater_outlet) && therm_outlet_channel.config() == ntc_heater_outlet
            && therm_ribs_channel.source() == adc.channel_raw_ptr(slot_heater_ribs) && therm_ribs_channel.config() == ntc_heater_ribs
            && current.raw_source() == adc.channel_raw_ptr(slot_current) && current.min_source() == adc.channel_min_ptr(slot_current)
            && current.max_source() == adc.channel_max_ptr(slot_current) && current.vdda_source() == adc.vdda_mv_ptr()
            && current.config() == shunt_config
            && heater.same_bindings(make_heater()) && hal::peripherals::htim1.Instance == TIM1 && hal::fan::tachometers_bound()
            && limiter.config() == limiter_config && &monitor.config() == &monitor_config
            && &element_fan_monitor.config() == &fan_monitor_config
            && &reference_monitor.config() == &reference_config && &sensor_report.config() == &sensor_report_config
            && &self_test.config() == &self_test_config
            && regulator.config() == regulator_config && outlet_limiter.config() == outlet_limiter_config;
        if (!bound) {
            fail_safe("a sensor or configuration binding changed");
        }
    }

    /// The latched faults, verified on every read (safety/redundant.hpp). Copies that disagree are taken as the
    /// union of both: a flipped bit can only add a latch, never clear one. No reset: it would clear the latches, and
    /// leave the fans off for some ten seconds while the ribs may be hot.
    uint16_t faults() {
        if (!latched_faults_store.consistent()) {
            const uint16_t repaired = latched_faults_store.value() | latched_faults_store.inverse_value();
            log_error(HTController, "Latched faults copies disagree: 0x%04x and 0x%04x, holding the union 0x%04x",
                latched_faults_store.value(), latched_faults_store.inverse_value(), repaired);
            latched_faults_store.set(repaired);
        }
        return latched_faults_store.value();
    }

    /// The only way up for the rail. A stuck heater or a failed switch test holds it off: the enable is then written
    /// inactive.
    void enable_rail() {
        const bool up = !(faults() & (mb::fault_heater_stuck | mb::fault_self_test));
        if (up && !heater.get_enable()) {
            // The bank charges through the shunt, and the baseline would follow it: capture a new one
            current.invalidate_baseline();
        }
        heater.set_enable(up);
    }

    void set_fan(size_t i, uint16_t permille) {
        if (fans[i].get_duty() == permille) {
            return;
        }
        if (permille > 0) {
            enable_rail(); // the rail must be up before any fan can turn
        }
        fans[i].set_duty(permille);
        // The baseline holds the fans' old draw: pause the heater and capture a new one. A change during the pause
        // restarts the settle.
        if (heater.get_duty() > 0 && current.is_zeroed()) {
            log_info(HTController, "Fan %u changed to %u permille while heating: heater paused %u windows to re-zero the current baseline",
                static_cast<unsigned>(i), static_cast<unsigned>(permille), static_cast<unsigned>(current_rezero_settle_windows));
        }
        current.invalidate_baseline();
    }

    /// The fan policy from the shared register map: fan_pwm_auto lets us decide (full speed while heating, off
    /// otherwise), anything else is the master's explicit duty. After a stop each fan keeps at least the duty it ran
    /// at until the heater has cooled, whatever the master asks.
    void apply_fan_policy(const mb::Control &control, bool heating) {
        for (size_t i = 0; i < fans.size(); ++i) {
            const uint16_t wire = control.fan_pwm[i];
            const uint16_t asked = wire != mb::fan_pwm_auto ? pwm_to_permille(wire) : (heating ? reg_fan_permille : 0);
            set_fan(i, std::max(asked, afterrun_permille[i]));
        }
    }

    /// One way: copies that disagree read as done, so a flipped bit cannot run the test again during a print
    bool self_test_done() {
        return self_test_done_store.value() || self_test_done_store.inverse_value();
    }

    void latch_cut(uint16_t fault, const char *reason) {
        const uint16_t latched = faults();
        if (!(latched & fault)) {
            log_error(HTController, "Heater cut: %s, until reset", reason);
        }
        latched_faults_store.set(latched | fault);
    }

    /// Latches the swap report when the outlet channel reads clearly above the ribs channel while the heater draws
    /// power. Report only.
    void detect_swapped_connectors(uint32_t now_ms, int32_t power_mw) {
        if (sensors_swapped) {
            return;
        }
        const auto outlet_channel = therm_outlet_channel.milli_celsius();
        const auto ribs_channel = therm_ribs_channel.milli_celsius();
        const bool contradicts = power_mw >= heater_pair_swap_min_power_mw && outlet_channel && ribs_channel
            && *outlet_channel - *ribs_channel > heater_pair_swap_margin_milli_k;
        swap_hold.update(contradicts, now_ms, heater_pair_swap_hold_ms);
        if (swap_hold.is_triggered()) {
            sensors_swapped = true;
            log_warning(HTController, "Heater sensors swapped: outlet channel %" PRId32 " ribs channel %" PRId32 " mC",
                *outlet_channel, *ribs_channel);
        }
    }

    bool afterrun_active() {
        return std::any_of(afterrun_permille.begin(), afterrun_permille.end(), [](uint16_t duty) { return duty != 0; });
    }

    /// The afterrun ends once every valid reading at the heater is below the release temperature. It never comes
    /// back by itself: without the heater the ribs cannot rise again.
    void release_afterrun_when_cooled() {
        if (!afterrun_active()) {
            return;
        }
        for (const auto &milli_c : { heater_temps.ribs, heater_temps.outlet }) {
            if (milli_c && *milli_c >= fan_afterrun_release_milli_c) {
                return;
            }
        }
        afterrun_permille = {};
        log_info(HTController, "Fans released: ribs %" PRId32 " outlet %" PRId32 " mC", heater_temps.ribs.value_or(0), heater_temps.outlet.value_or(0));
    }

    /// Nothing the ADC reads can be relied on while its reference is implausible or its scan has just restarted.
    /// Once per control window.
    bool reference_untrusted(uint32_t now_ms) {
        return reference_monitor.update({
            .now_ms = now_ms,
            .vdda_mv = adc.vdda_mv(),
            .scan_restarts = adc.dma_restarts(),
        });
    }

    /// The start-up test of the power switches, in place of the regular window until it is done: the fans stay off,
    /// the master's command waits, the monitors never see the test pulses, the snapshot stays not operational.
    void self_test_window(uint32_t now_ms) {
        // The test judges currents. While they cannot be trusted it waits at its first step, with both outputs off,
        // and the master hears why.
        const bool untrusted = reference_untrusted(now_ms);
        taskENTER_CRITICAL();
        snapshot.fault_flags = untrusted ? mb::fault_reference : 0;
        taskEXIT_CRITICAL();
        if (untrusted != self_test_waits) {
            self_test_waits = untrusted;
            log_warning(HTController, "Switch test %s", untrusted ? "waits for the ADC reference" : "starts over");
        }
        if (untrusted) {
            self_test.restart();
            heater.set_duty(0);
            heater.set_enable(false);
            heater.reassert();
            return;
        }
        const SelfTest::Step before = self_test.step();
        const SelfTest::Output out = self_test.update({
            .rail_ma = current.rail_ma(),
            .rail_max_ma = current.rail_max_ma(),
            .rail_settled = heater.rail_settled(now_ms),
            .hw_latch_active = heater.hardware_fault(),
        });
        heater.set_duty(out.duty_permille);
        if (out.enable) {
            enable_rail();
        } else {
            heater.set_enable(false);
        }
        heater.reassert();
        if (self_test.step() == before) {
            return;
        }
        if (self_test.passed()) {
            log_info(HTController, "Switch test passed, offset %" PRId32 " mA", self_test.offset_ma());
            // The loop's baseline was tracked through the test with the rail down and up: measure it again
            current.invalidate_baseline();
        } else if (self_test.done()) {
            log_error(HTController, "Switch test failed at %s: %" PRId32 " mA", SelfTest::name(self_test.failed_step()), self_test.failed_ma());
            latch_cut(mb::fault_self_test, "power switch test failed");
        } else {
            log_info(HTController, "Switch test: %s", SelfTest::name(self_test.step()));
        }
    }

    void log_temperatures() {
        // A sensor at a rail prints as 0; the cut-off reports it
        // Several lines: the log formats into 128 characters
        log_info(HTController, "CHAMBER %" PRId32 " (sensor %" PRId32 " + %" PRId32 " at bed %" PRId32 " gain %" PRId32 ") OUTLET %" PRId32 " RIBS %" PRId32 " mC",
            chamber_milli_c, therm_chamber.milli_celsius().value_or(0), chamber_offset_milli_c, bed_milli_c.value_or(-1), chamber_gain_permille,
            heater_temps.outlet.value_or(0), heater_temps.ribs.value_or(0));
        log_info(HTController, "HEATER duty %u, %" PRId32 " rail %" PRId32 " mA, vdda %" PRIu32 " mV, adc restarts %" PRIu32 ", baseline resets %u, limiter re-arms %u",
            static_cast<unsigned>(heater.get_duty()), current.heater_ma(), current.rail_ma(), adc.vdda_mv(), adc.dma_restarts(), static_cast<unsigned>(current.baseline_resets()), static_cast<unsigned>(limiter.rearms()));
        log_info(HTController, "FANS %" PRIu32 "/%" PRIu32 " rpm (%" PRIu32 "/%" PRIu32 " rejects)",
            fans[0].rpm(), fans[1].rpm(), fans[0].tachometer().rejects(), fans[1].tachometer().rejects());
    }

    /// Takes over the master's last command: starts and stops the regulator on the chamber target, drives the fans,
    /// writes the rail enable and keeps the bed Z and temperature for the chamber temperature. Before the first
    /// command it returns an all-zero Control: nothing heats.
    mb::Control follow_command(uint32_t now_ms) {
        const auto command = modbus_task::last_control();
        mb::Control control {};
        if (command) {
            control = *command;
            dead_man.window(control.activity);
        }
        chamber_gain_permille = piecewise_linear(chamber_z_gain_knots, control.bed_z_position);
        bed_milli_c.reset();
        if (command.has_value() && control.bed_temp != mb::temperature_invalid) {
            bed_milli_c = static_cast<int32_t>(control.bed_temp) * milli_c_per_decidegree;
        }
        const uint16_t target_ddeg = control.chamber_target_temp;
        const bool heating = target_ddeg != 0;
        // The start and stop edges compare the master's target, rewritten every 250 ms, with the regulators' state.
        // A regulator with a corrupted enable flag disagrees with the target. It is restarted or stopped in the same
        // window, before any duty is derived from it. Both regulators are checked: the outlet limiter disabled on its
        // own would lift the outlet cap.
        const bool started = heating && !(regulator.enabled() && outlet_limiter.enabled());
        const bool stopped = !heating && (regulator.enabled() || outlet_limiter.enabled());

        if (started) {
            regulator.start(now_ms);
            outlet_limiter.start(now_ms);
            afterrun_permille = {}; // the start policy sets the fans itself
            log_info(HTController, "Regulator start: target %u ddegC", static_cast<unsigned>(target_ddeg));
        }
        if (stopped) {
            regulator.stop();
            outlet_limiter.stop();
            heater.set_duty(0); // off is the exception: never defer de-energising to the next window
            // The rail stays enabled: a stop only zeroes the duty, the fans keep their supply
            for (size_t i = 0; i < fans.size(); ++i) {
                afterrun_permille[i] = fans[i].get_duty();
            }
            log_info(HTController, "Regulator stop, fans hold %u/%u permille until the heater cools",
                static_cast<unsigned>(afterrun_permille[0]), static_cast<unsigned>(afterrun_permille[1]));
        }
        release_afterrun_when_cooled();
        if (command) {
            apply_fan_policy(control, heating);
        }
        // The rail enable is written every window, in both directions. The pin is the only record of the rail state.
        // A flipped output bit lasts one window, and an idle board does not hold 24 V at the heater connector.
        const bool fans_asked = std::any_of(fans.begin(), fans.end(), [](const hal::Fan &fan) { return fan.get_duty() > 0; });
        if (heating || fans_asked) {
            enable_rail();
        } else {
            heater.set_enable(false);
        }
        heater.reassert();
        return control;
    }

    /// What the cut-offs decided in a window.
    struct CutOffs {
        uint16_t reported; ///< the mb::fault_* bits reported to the master
        bool cut; ///< the heater is held at 0
        bool cut_unlearned; ///< a cut that resets the integrals. A sensor drop-out shorter than the report does not.
    };

    /// Latches and logs the heater cut-offs.
    CutOffs evaluate_cut_offs(uint32_t now_ms, uint16_t duty_ran, int32_t power_mw, bool heating) {
        bool sensor_bad = false;
        for (const Thermistor *t : thermistors) {
            const auto milli_c = t->milli_celsius();
            if (!milli_c.has_value()) {
                sensor_bad = true;
            } else if (*milli_c >= trip_milli_c) {
                latch_cut(mb::fault_overtemp, "over-temperature");
            }
        }
        if (const auto outlet_milli_c = heater_temps.outlet) {
            if (*outlet_milli_c >= outlet_hold_milli_c) {
                outlet_hot = true;
            } else if (*outlet_milli_c <= outlet_release_milli_c) {
                outlet_hot = false;
            }
        }
        detect_swapped_connectors(now_ms, power_mw);
        // Computed every window, never stored. Not before the first command: there is no target to cut yet, and the
        // master reads the status before its first write, so a link fault there would be a false alarm at every start.
        const bool link_tripped = dead_man.tripped(command_timeout_windows);
        const bool hw_latch_active = heater.hardware_fault();
        if (hw_latch_active) {
            latch_cut(mb::fault_hw_overcurrent, "hardware over-current latch");
        }
        if (heating && current.is_zeroed() && current.heater_max_ma() > fw_trip_ma) {
            latch_cut(mb::fault_fw_overcurrent, "over-current");
        }
        const auto chamber_thermistor_milli_c = therm_chamber.milli_celsius();
        const HeaterMonitor::Faults monitored = monitor.update({
            .now_ms = now_ms,
            .duty_ran = duty_ran,
            .power_mw = power_mw,
            .rail_ma = current.rail_ma(),
            .have_measurement = current.is_zeroed(),
            .rail_enabled = heater.get_enable(),
            .hw_latch_active = hw_latch_active,
            .ribs_valid = heater_temps.ribs.has_value(),
            .ribs_milli_c = heater_temps.ribs.value_or(0),
            .chamber_valid = chamber_thermistor_milli_c.has_value(),
            .chamber_milli_c = chamber_thermistor_milli_c.value_or(0),
        });
        if (monitored.heater_stuck) {
            heater.set_enable(false); // the PWM is already 0, the rail is the only switch left; the fans stop too
            latch_cut(mb::fault_heater_stuck, "current at zero duty, rail switched off");
        }
        if (monitored.no_rise) {
            latch_cut(mb::fault_no_rise, "heater sensors do not rise over the chamber");
        }
        const uint16_t retrying = monitored.no_load ? mb::fault_no_load : 0;
        if (retrying & ~retry_faults) {
            log_error(HTController, "Heater cut: no load behind the duty, retry in %" PRIu32 " s", plausibility_retry_ms / 1000);
        }
        retry_faults = retrying;
        // A rail taken down by the hardware latch or the stuck-heater cut stops the fans on purpose: not a fan fault
        const bool fans_powered = heater.get_enable() && heater.rail_settled(now_ms) && !hw_latch_active;
        const bool stalled = element_fan_monitor.update({
            .now_ms = now_ms,
            .duty = fans[element_fan].get_duty(),
            .rpm = fans[element_fan].rpm(),
            .powered = fans_powered,
        });
        if (stalled) {
            latch_cut(mb::fault_fan, "element fan not turning");
        }
        const bool reference_bad = reference_untrusted(now_ms);
        // The cut follows a bad sensor at once. The master hears of it only once it has lasted.
        const bool sensor_reported = sensor_report.update(sensor_bad, now_ms);
        const uint16_t latched = faults();
        const bool cut_by_other = latched || retry_faults || outlet_hot || link_tripped || reference_bad;
        const bool cut = cut_by_other || sensor_bad;
        // A sensor drop-out shorter than the report cuts a window or two. The integrals survive it, so that a
        // flapping connector does not keep the regulator in its P-band.
        const bool cut_unlearned = cut_by_other || (sensor_bad && sensor_reported);
        const uint16_t reported = latched | (sensor_reported ? mb::fault_sensor : 0) | (link_tripped ? mb::fault_link : 0)
            | (hw_latch_active ? mb::fault_hw_latch_active : 0) | (outlet_hot ? mb::fault_outlet_hot : 0)
            | (sensors_swapped ? mb::fault_sensors_swapped : 0) | retry_faults | (reference_bad ? mb::fault_reference : 0);
        // Logged only while heating was asked for: at rest a silent master or an idle sensor is not news
        const bool cut_active = heating && cut;
        if (cut_active != was_cut) {
            if (cut_active) {
                log_warning(HTController, "Heater held at 0: %s%s%s%s%s%s", latched ? "latched " : "", retry_faults ? "retry " : "",
                    sensor_bad ? "sensor " : "", outlet_hot ? "outlet hot " : "", reference_bad ? "reference " : "", link_tripped ? "master silent" : "");
            } else {
                log_info(HTController, "Heater released");
            }
            was_cut = cut_active;
        }
        return { .reported = reported, .cut = cut, .cut_unlearned = cut_unlearned };
    }

    /// Runs the chamber regulator and the outlet limiter and turns the smaller output into a heater duty; 0 while
    /// the master asks for no heating or a cut-off holds the heater.
    uint16_t regulate(uint32_t now_ms, uint16_t target_ddeg, bool cut, bool cut_unlearned) {
        if (target_ddeg == 0) {
            return 0;
        }
        if (cut_unlearned) {
            // A heater that is held off must not be integrated against. A sensor drop-out shorter than the report is
            // the exception. Deliberately also on the self-clearing cuts: a short master silence costs the integrated
            // bias. Freeze it instead if that proves too slow. The outlet hold goes further: the limiter comes back
            // preloaded to zero power, so the heater returns over Ti rather than at once.
            regulator.reset_integral();
            if (outlet_hot) {
                outlet_limiter.preload_integral_min();
            } else {
                outlet_limiter.reset_integral();
            }
        }
        // Both tick together, and whichever is not the smaller one then tracks the other, so that each takes
        // over at its own setpoint from the operating power rather than from full power some kelvin later.
        const bool ticked = regulator.update(now_ms, static_cast<int32_t>(target_ddeg) * milli_c_per_decidegree);
        outlet_limiter.update(now_ms, outlet_setpoint_milli_c);
        // Full power is the neutral element of the min: a period without a valid outlet reading only happens with
        // the outlet thermistor faulty, and the sensor cut already holds the heater off then.
        const uint16_t outlet_ceiling = outlet_limiter.average_valid() ? outlet_limiter.output() : PERMILLE_MAX;
        if (ticked) {
            // Only the strictly larger output tracks. On a tie neither limits the other, and both are commonly
            // saturated at full power during warm-up, where tracking would wind the chamber integral down to its
            // minimum. Nothing runs the heater during a cut, so there is nothing to track.
            if (!cut) {
                if (outlet_ceiling < regulator.output()) {
                    regulator.track(outlet_ceiling);
                } else if (regulator.output() < outlet_ceiling) {
                    outlet_limiter.track(regulator.output());
                }
            }
            if (regulator.average_valid()) {
                // Two lines: the log formats into 128 characters
                log_info(HTController, "Regulator tick: avg %" PRId32 " mC, power %u, integral %" PRId32 " ppm",
                    regulator.average_milli_c(), static_cast<unsigned>(regulator.output()), regulator.integral_ppm());
                log_info(HTController, "Outlet tick: avg %" PRId32 " mC, ceiling %u, integral %" PRId32 " ppm, limit %u, heater %" PRId32 " mA",
                    outlet_limiter.average_valid() ? outlet_limiter.average_milli_c() : -1, static_cast<unsigned>(outlet_ceiling), outlet_limiter.integral_ppm(),
                    static_cast<unsigned>(limiter.limit()), current.heater_ma());
            } else {
                log_warning(HTController, "Regulator tick: no valid chamber sample this period, output 0");
            }
        }
        if (cut) {
            return 0;
        }
        // The output is a fraction of full power and the ceiling is the duty that delivers full power,
        // re-solved every window as the element's resistance moves -- so the duty is re-derived every window too.
        const uint16_t output = std::min(regulator.output(), outlet_ceiling);
        return static_cast<uint16_t>((static_cast<uint32_t>(limiter.limit()) * output) / PERMILLE_MAX);
    }

    /// Hands what this window measured and applied to the Modbus task.
    void publish(uint16_t applied, uint16_t reported) {
        taskENTER_CRITICAL();
        snapshot.temps_milli_c = { therm_chamber.milli_celsius(), heater_temps.outlet, heater_temps.ribs };
        snapshot.chamber_milli_c = snapshot.temps_milli_c[0] ? std::optional(chamber_milli_c) : std::nullopt;
        snapshot.applied_permille = applied;
        // A fan on a rail that is down does not turn, whatever its duty
        const bool rail_up = heater.get_enable() && !heater.hardware_fault();
        for (size_t i = 0; i < fans.size(); ++i) {
            snapshot.fan_permille[i] = rail_up ? fans[i].get_duty() : 0;
            snapshot.fan_rpm[i] = static_cast<uint16_t>(std::min<uint32_t>(fans[i].rpm(), UINT16_MAX));
        }
        snapshot.duty_sum_permille += applied;
        snapshot.duty_windows++;
        snapshot.operational = true;
        snapshot.fault_flags = reported;
        snapshot.heater_peak_ma = std::max(snapshot.heater_peak_ma, current.heater_max_ma());
        snapshot.heater_ma_sum += current.heater_ma();
        taskEXIT_CRITICAL();
    }

    void window(uint32_t now_ms) {
        check_bindings();
        // The window is annotated with the duty that ran WHILE it was measured, before anything reacts to it
        const uint16_t duty_ran = heater.get_duty();
        adc.close_window();
        empty_windows = adc.samples() == 0 ? empty_windows + 1 : 0;
        if (empty_windows >= adc_stall_windows) {
            log_error(HTController, "ADC stalled for %" PRIu32 " windows, resetting", empty_windows);
            hal::reset_after_log();
        }
        for (Thermistor *t : thermistors) {
            t->update();
        }
        for (hal::Fan &fan : fans) {
            fan.loop(now_ms);
        }
        heater_temps = heater_pair();
        // The gain and the bed are from the previous window's command: 50 ms behind, which changes nothing measurable
        const auto thermistor_milli_c = therm_chamber.milli_celsius();
        chamber_offset_milli_c = 0;
        chamber_milli_c = 0;
        if (thermistor_milli_c) {
            if (bed_milli_c) {
                chamber_offset_milli_c = chamber_correction_milli_c(chamber_gain_permille, *bed_milli_c, *thermistor_milli_c, chamber_rise_max_milli_k);
            }
            chamber_milli_c = *thermistor_milli_c + chamber_offset_milli_c;
            regulator.sample(chamber_milli_c);
        }
        if (heater_temps.outlet) {
            outlet_limiter.sample(*heater_temps.outlet);
        }
        current.update(duty_ran);
        if (!self_test_done()) {
            self_test_window(now_ms);
            if (self_test.done()) {
                self_test_done_store.set(true);
            }
            return;
        }
        if (!self_test.passed()) {
            latch_cut(mb::fault_self_test, "power switch test state lost");
        }
        const int32_t power_mw = static_cast<int32_t>((static_cast<int64_t>(current.heater_ma()) * rail_mv) / 1000);

        const mb::Control control = follow_command(now_ms);
        const bool heating = control.chamber_target_temp != 0;
        const auto [reported, cut, cut_unlearned] = evaluate_cut_offs(now_ms, duty_ran, power_mw, heating);

        // The master's duty cap, a MIN like the limiter, never a bypass
        const uint16_t requested = std::min(regulate(now_ms, control.chamber_target_temp, cut, cut_unlearned), pwm_to_permille(control.heater_pwm_max));

        limiter.update(requested, duty_ran, power_mw, current.is_zeroed(), cut);

        // The limiter applies last and as a MIN: it can never raise duty above what was asked for. Nothing loads the
        // rail until the capacitor bank behind the enable has charged, or while there is no current baseline. The
        // limiter has already seen the request, so it holds its ceiling through the pause instead of re-arming.
        uint16_t applied = std::min(requested, limiter.limit());
        if (!heater.rail_settled(now_ms) || !current.is_zeroed()) {
            applied = 0;
        }
        heater.set_duty(applied);

        publish(applied, reported);

        if (ticks_diff(now_ms, next_temp_log_ms) >= 0) {
            next_temp_log_ms = now_ms + temp_log_period_ms;
            log_temperatures();
        }
    }

    /// Configures the heater, fans and ADC and parks every output. Brings the outputs up in the order that cannot
    /// energise anything early: the enable line goes out inactive before the PWM pins are handed to their timers.
    void init() {
        log_debug(HTController, "Init: timers and ADC pins");
        hal::heater::init_timer();
        hal::fan::init_timer();
        hal::adc::init_peripherals();
        log_debug(HTController, "Init: heater outputs, locking the timer, clearing the fault latch");
        heater.configure();
        // Between the channel configuration and the start: the first write to the timer's BDTR is the one that locks
        hal::safety::lock_heater_timer();
        heater.start();
        log_debug(HTController, "Init: fans");
        for (hal::Fan &fan : fans) {
            fan.setup();
        }
        hal::fan::init_tachometer();
        log_debug(HTController, "Init: ADC");
        adc.setup();
        // Last, once every heater pin and the timer hold their final configuration: locks them in hardware, routes the
        // system faults into the timer's break input and reads it all back
        log_debug(HTController, "Init: locking the heater hardware");
        hal::safety::lock_heater_hardware();
    }

} // namespace

void run() {
    init();
    log_debug(HTController, "Control task running, a window every %" PRIu32 " ms", power_window_ms);

    TickType_t last_wake = xTaskGetTickCount();
    uint32_t pass = 0;
    // The watchdog is kicked behind the window, never on the bare loop pass: the kick proves that a window ran, not
    // only that the task woke up. The budget is three windows: a window may run late by two.
    watchdog::Subsystem wd { watchdog_budget_control_ms };
    bool hardware_held = true;
    bool first_window_logged = false;
    for (;;) {
        // Wakes on a fixed grid, so neither a pass nor a window drifts by how long the previous one took
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(control_task_period_ms));
        adc.loop(); // fold DMA samples continuously, not just on the window tick

        // A register that stops holding withholds the watchdog kick (vApplicationTickHook): name it before the reset
        const bool holds = hal::safety::heater_hardware_configured();
        if (hardware_held && !holds) {
            hal::safety::log_heater_hardware_mismatch();
        }
        hardware_held = holds;

        if (++pass < passes_per_window) {
            continue;
        }
        pass = 0;
        window(ticks_ms());
        wd.kick();
        if (!first_window_logged) {
            first_window_logged = true;
            log_debug(HTController, "First control window closed");
        }
    }
}

Snapshot take_snapshot() {
    taskENTER_CRITICAL();
    const Snapshot copy = snapshot;
    snapshot.duty_sum_permille = 0;
    snapshot.duty_windows = 0;
    snapshot.heater_peak_ma = 0;
    snapshot.heater_ma_sum = 0;
    taskEXIT_CRITICAL();
    return copy;
}

} // namespace htcontroller::control_task

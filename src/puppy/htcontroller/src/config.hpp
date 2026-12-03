#pragma once

#include <control/permille.hpp>
#include <control/piecewise_linear.hpp>
#include <control/thermistor.hpp>
#include <htcontroller/modbus.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>

/// Every tunable of the HT controller heating loop, in one place.
///
/// Each value carries a provenance tag:
///   NETLIST  - read from the KiCad netlist of PCB-FDM-XL-HTController
///   NOTE     - the designer's annotation on a schematic sheet
///   DRAWING  - the part drawing, named by its PN number
///   MEASURED - measured on silicon
///   ASSUMED  - a guess that nothing has contradicted yet
///   DECISION - set by the PD-12024 integration, differs from the reference on purpose
/// Nothing outside this header may carry a number that describes the hardware or the regulation.
/// Plain constants and constexpr helpers only, no HAL: host unit tests include it.
namespace htcontroller::config {

// -- Timers --------------------------------------------------------------------------------------------------------
// One APB with prescaler 1, so every timer sees the 64 MHz core clock.

// Heater on TIM1_CH2: NOTE "f = 20kHz"; 64 MHz / 20 kHz = 3200 exactly, three times finer than the per-mille interface.
constexpr uint32_t heater_pwm_psc = 0;
constexpr uint32_t heater_pwm_arr = 3199;

// Fans on TIM3, 25 kHz (64 MHz / 2560), inside the fans' 20-30 kHz specification.
constexpr uint32_t fan_pwm_psc = 0;
constexpr uint32_t fan_pwm_arr = 2559;

// Fan tachometers: TIM15 input capture at 125 kHz (64 MHz / 512), 8 us resolution.
// One counter wrap (524 ms) is longer than tach_stale_ms, so the 16-bit difference cannot alias.
// Input filter fDTS/4, N = 8: ASSUMED, the value the xBuddy extension uses (false edges on long wires).
// Holdoff 300 us: MEASURED on the ELDEV-589 board. A longer holdoff swallows the real edges after a glitch.
constexpr uint32_t tach_psc = 511;
constexpr uint32_t tach_tick_hz = 125'000;
static_assert(64'000'000 / (tach_psc + 1) == tach_tick_hz);
constexpr uint32_t tach_filter = 0b0111;
constexpr uint32_t tach_pulses_per_rev = 2; // DECISION: usual for a 4-wire fan. ~3350 rpm at full speed MEASURED.
constexpr uint32_t tach_holdoff_us = 300;
constexpr uint32_t tach_stale_ms = 500; // no accepted edge for this long == stopped
static_assert(tach_stale_ms * tach_tick_hz / 1000 <= 65535, "an interval up to the staleness time must fit in one counter wrap");

// ADC trigger on TIM6. 20 kHz / 4330.76 Hz = 4.618, so successive scans land 0.618 of a PWM period apart (the golden
// ratio), spreading the samples over the whole period. Do NOT round to a divisor of 20 kHz.
constexpr uint32_t adc_trig_psc = 0;
constexpr uint32_t adc_trig_arr = 14777;
constexpr uint32_t adc_sample_rate_hz = 4331;
constexpr uint16_t adc_dma_scans = 256; // 59 ms of headroom for the fold loop

// VDDA of the factory VREFINT calibration: 3.0 V on the G0 family, NOT the 3.3 V of the part this design came from.
constexpr uint32_t vrefint_cal_mv = 3000;

// -- Current sense -------------------------------------------------------------------------------------------------
// 2 mOhm shunt into a TSC103 at gain 100 (NOTE: 0.2 V/A). MEASURED against a current probe at ~14 A: the chain
// reads 0.87 % low, so 200000 x 13.82/13.94. The shunt carries the heater AND both fans.
constexpr uint32_t shunt_uv_per_a = 198278;
constexpr uint32_t rail_mv = 24000; // ASSUMED: no rail voltage sense anywhere on this board
// DECISION: the heater current is the rail current minus a baseline captured while the heater is off: the fans' draw
// at that time. A fan duty change while the heater runs (an explicit fan command from the master) makes the baseline
// wrong by up to the fans' draw. A baseline too high lets the limiter deliver more than the budget. So every fan duty
// change drops the baseline, and a new one is captured after this many windows at duty 0. While heating, the heater
// pauses for them. At duty 0 the wait costs nothing. The pause is not a cut: the regulators keep their integrals.
// DECISION: the fan spin-up time (fan_spinup_ms, 3 s). A fan draws more while it accelerates, and a baseline taken
// then is too high, the unsafe direction. The spin-up time leaves a margin over the draw step itself.
constexpr uint16_t current_rezero_settle_windows = 60;

// Firmware over-current trip, below the 15.17 A hardware latch (R13 = 8k2 || 4k7, the rework fitted on every board)
// so firmware reacts first. 9 % above a 320 W run (13.33 A) and below the sense chain's 16.6 A clip. DECISION: the
// reference HEAD carried a temporary 17 A latch-test value; this is the production figure.
constexpr int32_t fw_trip_ma = 15000;

// -- Heater power budget -------------------------------------------------------------------------------------------
// The limiter's budget, a constant of its configuration. The master cannot change it, and a word in RAM with a
// setter could raise the power when corrupted. The control task compares the limiter's copy with this source every
// window. The only bound is arithmetic: the limiter computes budget * 1000 in uint32, so anything past ~4294 W
// overflows.
constexpr uint32_t budget_mw = 320'000;
static_assert(budget_mw > 0 && budget_mw <= UINT32_MAX / PERMILLE_MAX);

// The element's MINIMUM resistance (PTC, Curie region), which sizes the soft start. ASSUMED: 20 A cold (~1.2 ohm)
// and the 0.515x Curie ratio borrowed from ELDEV-584's element.
constexpr uint32_t heater_r_min_mohm = 620;
constexpr uint32_t worst_case_mw = (rail_mv * rail_mv) / heater_r_min_mohm;

// Limiter dynamics: opening slew ~400 per-mille/s, unit gain so each window applies its solution in full (MEASURED:
// a damped loop lags a PTC more than it gains in noise), a cut deeper than 10 % is a real excursion and goes
// undamped, under 5 W the load is absent.
constexpr uint16_t limiter_slew_per_window = 20;
constexpr uint8_t limiter_gain_num = 1;
constexpr uint8_t limiter_gain_den = 1;
constexpr uint8_t limiter_hard_cut_pct = 90;
constexpr int32_t limiter_load_present_mw = 5000;

// -- Heater cut-offs -----------------------------------------------------------------------------------------------
// DECISION: over-temperature on any of the three sensors, latched until reset. The outlet hold below has already
// stopped the heater, so a reading above this means the regulation has failed.
// MEASURED (Grafana, full duty): the ribs read at most 8 K above the outlet. At the outlet hold the ribs read about
// 84 C. The trip also checks the higher heater reading, so a loose sensor cannot hide the real outlet air.
constexpr int32_t trip_milli_c = 90'000;
// DECISION: the heater outlet air limit. The limit is the ribs cover, which may reach 70 C at most. MEASURED with an
// external sensor at full fan duty: at a 70 C outlet the air at the cover is 65 C. The regulation keeps the outlet
// at its setpoint below; the hold is only a safety backstop that normal operation does not reach.
// The heater is held at 0 from the upper value until the outlet has cooled to the lower one, whatever the regulator
// asks for; the fans keep their policy meanwhile. A hold, not a latch.
constexpr int32_t outlet_hold_milli_c = 76'000;
constexpr int32_t outlet_release_milli_c = 72'000;
constexpr int32_t ribs_over_outlet_max_milli_k = 8'000; // MEASURED, see trip_milli_c
static_assert(trip_milli_c - (outlet_hold_milli_c + ribs_over_outlet_max_milli_k) >= 5'000, "keep 5 K margin to the trip");
// DECISION: when the regulator stops, each fan keeps the duty it ran at until BOTH the ribs and the outlet air read
// below this; the airflow that was cooling the ribs must not vanish while they are hot. A fan that was not running
// stays off, it took nothing away. The outlet sensor reads the chamber air, so after a hot print this holds until
// the air at the heater has cooled. An invalid reading does not hold the fans. A missing sensor holds the heater
// off instead.
constexpr int32_t fan_afterrun_release_milli_c = 50'000;
// DECISION: an open or shorted thermistor cuts the heater at the window that reads it. The master is told only once
// the fault has lasted the raise time, and then for at least the hold time after the last bad window. The master's
// warning follows the bit's edges, so a connector that drops out every few seconds shows the dialog once per
// episode. A single drop-out shorter than the raise time is not reported. The cut is logged either way.
constexpr uint32_t sensor_report_raise_ms = 2000;
constexpr uint32_t sensor_report_hold_ms = 30'000;
// Dead-man's switch on the master's activity counter: 5 s, counted in control windows rather than in time so that
// a corrupted count is late by a bounded number of windows. DECISION: keep.
constexpr uint8_t command_timeout_windows = 100;
constexpr uint32_t fault_reset_pulse_ms = 2; // ~D_RS_RESET low this long at boot, never at runtime
constexpr uint32_t rail_settle_ms = 200; // the capacitor bank charges slowly after D_ENABLE rises; no heater until then
constexpr uint32_t power_window_ms = 50; // the control window
static_assert(command_timeout_windows * power_window_ms == 5000);
// A realign after an ADC overrun can empty at most one window. More windows in a row without a sample mean the ADC
// or its DMA has stopped and every reading is frozen: the board resets, which takes the heater off.
constexpr uint32_t adc_stall_windows = 3;

// -- Heater plausibility -------------------------------------------------------------------------------------------
// Faults the trips above cannot see. Each must hold for its time. A stuck heater and no rise then latch. No load
// guards a service condition, not a hazard: an element that draws nothing cannot overheat. It holds the heater off
// for the retry time and then lets it try again.
//
// DECISION: the retry time. Long enough for a thermal cutout to close again; a fault that stays costs one hold
// time of heater duty per retry.
constexpr uint32_t plausibility_retry_ms = 30'000;
//
// DECISION: the no-load check needs at least this duty. At 250 permille the element gives >= 29 W (ASSUMED 5 ohm),
// well above the baseline's error and limiter_load_present_mw. At a cold start the fans run 5 s at duty 0 first.
constexpr uint16_t no_load_min_duty_permille = 250;
constexpr uint32_t no_load_hold_ms = 2000;
// DECISION: rail current at duty 0 that only a stuck heater can draw. ASSUMED: fans < 1 A each together with
// their start-up current, element >= 13 A. The hold is longer than the fan start (about 1 s) and the bank charge.
// DECISION: the latch switches the rail off, fans included, against the fan afterrun. The heater and the fans share
// the rail, and its enable is the only switch left. An element powered without control is the greater danger;
// without the rail it cools without airflow, as after a power loss.
constexpr int32_t stuck_rail_ma = 3000;
constexpr uint32_t stuck_hold_ms = 3000;
// DECISION: judged only at this measured power, ribs sensor against the chamber thermistor. It reads the higher
// heater sensor, so it fires only with both out of the hot air: the outlet hold and the trip cannot see the element
// then, so it latches.
// MEASURED on beta1: the ribs read over 18 K above the chamber while heating, at least 5.6 K per 100 W.
// ASSUMED 4.7 K per 100 W gives ~9 K at 200 W. With the heater off and a hot bed the ribs read within ~2 K of
// the chamber at 40 to 60 C, so 2 K after 2 min leaves a margin on both sides. A window under the power restarts the hold.
constexpr int32_t no_rise_min_power_mw = 200'000;
constexpr int32_t no_rise_min_milli_k = 2000;
constexpr uint32_t no_rise_hold_ms = 120'000;

// -- Power switch self-test ----------------------------------------------------------------------------------------
// At every application start, before the first regular control window, both power switches are walked through their
// four states and the rail current is judged at each (control/self_test.hpp). The shunt sits between the rail enable
// and the heater switch, so with the enable off it reads the amplifier offset alone (NETLIST). A failure holds the
// heater AND the rail off until reset: whichever switch failed, the other is the only one left.
//
// DECISION: the test duty is the limiter's cold soft start or less. The test loads the element no harder than the
// first regulator window.
// The test refuses a sample over the firmware trip, like the loop. MEASURED on beta1 (2026-10-30): the sense chain
// filters the PWM, so a PTC's cold spike never shows and this rule costs nothing.
// MEASURED there, cold element: offset 73 mA with +-40 mA of noise. Window average within 25 mA of the offset where
// no current may flow. 2.2 A average at 250 permille (~2.75 ohm). The capacitor bank behind the shunt draws an
// inrush (3.9 A peak) when the enable rises. It ends inside the rail's settle time. After the enable falls, only the
// amplifier's ~2 ms tail follows, and one window covers it.
// MEASURED (2026-11-18), a restart while heating, the fans stopped by the reset: at ribs 86 C the element
// reads 3.7 A (~1.6 ohm) against 2.3 A cold at 29 C, and the offset is 132 mA. A warm PTC below its Curie region
// reads more, not less.
// DECISION: no current may read above 300 mA. That is twelve times the 25 mA measured where none flows, twice the
// warm offset and a seventh of the cold reading.
// DECISION: the range is 0.5 to 10 A. The low end is under a quarter of the cold reading and over ten times the
// noise, so no current (open switch, missing element) is clear. The high end covers the element at its minimum
// resistance. It stays under the firmware trip, which catches a short.
constexpr uint16_t self_test_duty_permille = 250;
constexpr uint8_t self_test_settle_windows = 1; // one window after every output change, which covers the amplifier's tail
constexpr uint8_t self_test_measure_windows = 2;
// DECISION: 1 s, over twice the longest step (the rail settle time plus the settle and the judged windows)
constexpr uint8_t self_test_step_timeout_windows = 20;
static_assert(self_test_step_timeout_windows * power_window_ms
        >= 2 * (rail_settle_ms + (self_test_settle_windows + self_test_measure_windows) * power_window_ms),
    "the timeout must not cut a healthy step");
constexpr int32_t self_test_off_max_ma = 300;
constexpr int32_t self_test_on_min_ma = 500;
constexpr int32_t self_test_on_max_ma = 10'000;
static_assert(self_test_on_max_ma >= static_cast<int32_t>((rail_mv * self_test_duty_permille) / heater_r_min_mohm) && self_test_on_max_ma < fw_trip_ma,
    "the range holds the element at its minimum resistance and ends under the trip");
static_assert(self_test_duty_permille <= (budget_mw * PERMILLE_MAX) / worst_case_mw, "the test loads the element no harder than the soft start");

// -- Fan interlock -------------------------------------------------------------------------------------------------
// Judged on the MEASURED rpm, not on the duty. Below the self-start duty a fan is not expected to turn.
// Floor and self-start duty come from the ELDEV-589 bring-up (~3350 rpm at full speed).
// DECISION: only fan 0, over the element, is monitored, and it gates the heater. Fan 1 is not fitted. A fan fault
// latches until reset.
constexpr uint16_t fan_self_start_permille = 100;
constexpr uint32_t fan_min_rpm = 300;
constexpr uint32_t fan_spinup_ms = 3000; // ASSUMED: from power and command to a readable speed
static_assert(current_rezero_settle_windows * power_window_ms == fan_spinup_ms, "the baseline settles for the fan spin-up");
constexpr uint32_t fan_fault_hold_ms = 2000;
constexpr size_t element_fan = 0;
static_assert(element_fan < modbus::fan_count);

// -- ADC reference -------------------------------------------------------------------------------------------------
// VDDA is measured against VREFINT every window. The thermistors are ratiometric, but the shunt current scales with
// VDDA, and so do the limiter's power, the over-current trip and the plausibility checks. The conversion corrects
// for the measured VDDA. A value outside this window is a fault in the measuring chain (the 3V3 regulator, the
// VREFINT calibration word, the ADC itself), and no reading can be trusted.
// ASSUMED: 3300 mV nominal, with a margin past a 3 % regulator and the VREFINT accuracy. Check against the regulator
// on the netlist.
// A scan restart after an ADC overrun means the DMA was held off the bus for longer than one conversion. The
// readings count as suspect for this long after it, so that one event also reaches the master.
// The heater is held off while either lasts. Nothing latches.
constexpr uint32_t vdda_min_mv = 3150;
constexpr uint32_t vdda_max_mv = 3450;
constexpr uint32_t adc_restart_hold_ms = 10'000;

// -- Chamber regulator ---------------------------------------------------------------------------------------------
// A proportional band on the chamber temperature (the CHAMBER thermistor on PA4 plus its share of the bed's rise,
// see below) with an integral term: full power at or below the setpoint, falling linearly to zero at setpoint +
// band, the integrator working the band's bias off so the chamber holds at the setpoint. The output is a fraction
// of the limiter's budget, so the band is linear in watts.
//
// DECISION, from the chamber identification on two 18 h prints: a 4 K band (80 W/K) rang with a 10 min period while
// the bed sat between the sensor and the heater inlet (150 s transport delay, gain margin 1.55) and held 61-62 C.
// The 7 K band (45.7 W/K) with Ti = 10 min keeps a gain margin of 2.55 at that delay, stays stable at 200 s with
// 30 % more heater gain, and holds the chamber within +-0.5 K of 60 C for 90 % of the print.
// The setpoint is xlBuddy's target, passed to the regulator every window. No copy of it is kept here.
constexpr uint32_t reg_band_milli_k = 7000; // zero heater power at setpoint + 7 K
constexpr uint32_t reg_ti_ms = 600'000; // integral time 10 min; 0 restores the pure band
constexpr uint32_t reg_period_ms = 5000; // boxcar mean of the 50 ms samples inside it (~100)
constexpr uint16_t reg_fan_permille = PERMILLE_MAX; // both fans while regulating, unless xlBuddy says otherwise
// DECISION: the highest chamber target xlBuddy may ask for.
constexpr int32_t chamber_target_max_milli_c = 60'000;

// -- Outlet air limiter --------------------------------------------------------------------------------------------
// A second regulator of the same kind on the outlet air, and the heater runs at the smaller of the two outputs. The
// integral works the band's bias off so the outlet settles AT the setpoint instead of climbing through the band;
// the hold above remains the backstop for an overshoot, where the proportional part alone still gives most of the
// power. The larger of the two tracks the smaller one, so the limiter takes over the moment the outlet passes its
// setpoint whatever the chamber asks for.
//
// DECISION, from the beta1 logs of 2026-10-19/21: at a 60 C chamber the full budget drives the outlet past 76 C,
// so a bare hold cycled the heater off and on every ~3.5 min and the chamber sat 1 K under the setpoint on the
// average. MEASURED: a 7 K band (46 W/K) rang with a 55 s period and grew, so that is the ultimate gain and period.
// The band is twice the ultimate one, half the gain, for a gain margin of 2; Ti is twice the period, as in
// Tyreus-Luyben. The setpoint sits 3 K under the hold and keeps the ribs cover at about 68 C (see the hold above).
// A lower setpoint leaves the chamber short of 60 C: near the end of a tall print the bed is next to the heater
// intake and the intake air alone brings the outlet close to the setpoint.
// A hold leaves the limiter preloaded to zero power, so the heater comes back at a fraction of the budget and
// climbs over Ti, not at once.
constexpr int32_t outlet_setpoint_milli_c = 73'000;
constexpr uint32_t outlet_band_milli_k = 14'000;
constexpr uint32_t outlet_ti_ms = 120'000;
static_assert(outlet_hold_milli_c > outlet_setpoint_milli_c);

// -- Chamber temperature recalculation -----------------------------------------------------------------------------
// The CHAMBER thermistor sits at the X-carriage level, above the bed, so it reads lower than the print area by a
// share of the bed's rise over it. The share depends on the bed Z position. The chamber temperature the regulator
// holds and xlBuddy reports is
//     thermistor + chamber_z_gain(bed Z) * clamp(bed - thermistor, 0, chamber_rise_max)
// with the gain in per-mille, interpolated linearly between the knots (Z in mm) and held beyond the ends. A bed no
// warmer than the thermistor adds nothing, so with the bed off the chamber is the thermistor.
// MEASURED (2026-11-20/21, four prints on two printers): the knots from Z 40 up, against air probes on the X carriage
// during prints with the bed at 110 C, the thermistor read with a beta of 4267 K. The estimate follows the carriage
// air within 1 K from Z 8 up. The gain is not monotonic in Z.
// DECISION: the Z 0 knot. No gain fits below Z 8: the carriage air equals the thermistor during the heat-up and is
// 15 K over it during the first layer. The gain there lies between the two.
constexpr auto chamber_z_gain_knots = std::to_array<Knot>({
    { 0, 160 },
    { 40, 160 },
    { 110, 85 },
    { 205, 5 },
    { 300, 15 },
    { 360, 50 },
});
static_assert(knots_sorted(chamber_z_gain_knots) && chamber_z_gain_knots.front().x == 0);
// DECISION: the correction stops growing at this rise
constexpr int32_t chamber_rise_max_milli_k = 63'000;

// -- Thermistors ---------------------------------------------------------------------------------------------------
// 100 k NTC to ground, pull-up to 3V3, read at the divider node. The pull-up differs per channel on purpose: 4k7 on
// the channel laid out for the element ribs peaks the divider's sensitivity at ~100 C, 33k 0.1 % on the two air
// channels at ~43 C (chamber) and ~44 C (outlet).
// The two heater sensors are identical parts on swappable connectors. The control loop takes their roles from
// the order of the readings, not from the channel. The pull-up only sets the resolution.
constexpr float ntc_r25_ohm = 100000.0f; // DRAWING, both parts; MEASURED
// DRAWING PN000000495: Semitec 104NT-4-R025H42G, B25/85
constexpr float ntc_chamber_beta_k = 4267.0f;
// DRAWING PN000000494: B25/50, rated to 150 C
constexpr float ntc_heater_beta_k = 3950.0f;
constexpr float ntc_pullup_heater_ribs_ohm = 4700.0f; // PA5, netlist A_NTC_HEATER
constexpr float ntc_pullup_heater_outlet_ohm = 33000.0f; // PB2, netlist A_NTC_CHAMBER
constexpr float ntc_pullup_chamber_ohm = 33000.0f; // PA4, netlist A_NTC_AMBIENT
// One complete config per channel, so the pull-up is never passed loose: the series-protection value in its place
// reads over 90 C in a 25 C room.
constexpr NtcConfig ntc_heater_ribs { .r25_ohm = ntc_r25_ohm, .beta_k = ntc_heater_beta_k, .pullup_ohm = ntc_pullup_heater_ribs_ohm };
constexpr NtcConfig ntc_heater_outlet { .r25_ohm = ntc_r25_ohm, .beta_k = ntc_heater_beta_k, .pullup_ohm = ntc_pullup_heater_outlet_ohm };
constexpr NtcConfig ntc_chamber { .r25_ohm = ntc_r25_ohm, .beta_k = ntc_chamber_beta_k, .pullup_ohm = ntc_pullup_chamber_ohm };
// 12-bit readings; a node sitting at either rail is a sensor fault, not a temperature.
constexpr uint16_t adc_full_scale = 4095;
constexpr uint16_t ntc_open_raw = 4060; // at or above: node at 3V3, sensor open
constexpr uint16_t ntc_short_raw = 20; // at or below: node at ground, sensor shorted

// DECISION: a swap of the heater connectors does not affect the regulation. This latch only reports it.
// The outlet channel above the ribs channel by the margin, for this long at this power, means a swap.
// The margin is under the ~2.8 K lead of the ribs at a 60 C chamber (MEASURED on beta1). Judged only at the
// no-rise power: with the heater off and the fans in afterrun, the readings can cross.
constexpr int32_t heater_pair_swap_margin_milli_k = 2000;
constexpr int32_t heater_pair_swap_min_power_mw = no_rise_min_power_mw;
constexpr uint32_t heater_pair_swap_hold_ms = 60'000;

// -- Modbus scaling ------------------------------------------------------------------------------------------------
constexpr uint16_t modbus_pwm_max = 255; // Control::heater_pwm_max, Control::fan_pwm, Status::heater_pwm
/// Modbus PWM to per-mille and back, both rounded to nearest, so a round trip returns the same PWM
constexpr uint16_t pwm_to_permille(uint16_t pwm) {
    return static_cast<uint16_t>((std::min(pwm, modbus_pwm_max) * uint32_t { PERMILLE_MAX } + modbus_pwm_max / 2) / modbus_pwm_max);
}
constexpr uint16_t permille_to_pwm(uint16_t permille) {
    return static_cast<uint16_t>((std::min(permille, PERMILLE_MAX) * uint32_t { modbus_pwm_max } + PERMILLE_MAX / 2) / PERMILLE_MAX);
}
static_assert(std::ranges::all_of(std::views::iota(uint16_t { 0 }, uint16_t { modbus_pwm_max + 1 }),
    [](uint16_t pwm) { return permille_to_pwm(pwm_to_permille(pwm)) == pwm; }));
constexpr int32_t milli_c_per_decidegree = 100;

// -- Watchdog ------------------------------------------------------------------------------------------------------
// The independent watchdog runs from the 32 kHz LSI: prescaler 32 and reload 999 give 1.0 s, the same window the
// bootloader hands over with. It is kicked from the tick hook only while every task has reported within its budget.
constexpr uint32_t iwdg_prescaler = 3; // the IWDG_PR register value for LSI / 32; no HAL here, this header is host-portable
constexpr uint32_t iwdg_reload = 999;
// Per-task budgets in milliseconds, each several times the task's longest legitimate pause
constexpr uint16_t watchdog_budget_control_ms = 150; // kicked once per 50 ms window
constexpr uint16_t watchdog_budget_modbus_ms = 500; // bounded by the receive timeout below
constexpr uint16_t watchdog_budget_main_ms = 2000; // 1 s period
// The Modbus task wakes at least this often even on a silent bus, so it can report to the watchdog
constexpr uint32_t rs485_receive_timeout_ms = 100;

// -- Control task --------------------------------------------------------------------------------------------------
// Folds the ADC DMA buffer every pass (it flags an overrun past 3/4 of adc_dma_scans, i.e. ~44 ms) and closes a
// control window every passes_per_window passes.
constexpr uint32_t control_task_period_ms = 10;
static_assert(power_window_ms % control_task_period_ms == 0, "a control window must be a whole number of passes");
constexpr uint32_t passes_per_window = power_window_ms / control_task_period_ms;
constexpr uint32_t control_task_stack_words = 384;
constexpr uint32_t temp_log_period_ms = 1000;

static_assert(chamber_target_max_milli_c == modbus::chamber_target_temp_max * milli_c_per_decidegree,
    "the regulator's clamp and the register map's cap must agree");

} // namespace htcontroller::config

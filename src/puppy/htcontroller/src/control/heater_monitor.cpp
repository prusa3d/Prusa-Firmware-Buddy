#include "heater_monitor.hpp"

HeaterMonitor::Faults HeaterMonitor::update(const Input &in) {
    const bool load_judged = in.duty_ran >= config_.no_load_min_duty_permille && in.have_measurement && !in.hw_latch_active;
    const bool no_load = load_judged && in.power_mw < config_.load_present_mw;

    // The absolute rail current: the baseline is taken at duty 0, so the corrected current would hide a stuck heater
    const bool stuck = in.duty_ran == 0 && in.rail_enabled && in.rail_ma > config_.stuck_rail_ma;

    const bool rise_judged = in.power_mw >= config_.no_rise_min_power_mw && in.ribs_valid && in.chamber_valid;
    const bool no_rise = rise_judged && in.ribs_milli_c - in.chamber_milli_c < config_.no_rise_min_milli_k;

    no_load_.update(no_load, in.now_ms, config_.no_load_hold_ms);
    stuck_.update(stuck, in.now_ms, config_.stuck_hold_ms);
    no_rise_.update(no_rise, in.now_ms, config_.no_rise_hold_ms);
    return {
        .no_load = no_load_retry_.update(no_load_.is_triggered(), in.now_ms, config_.retry_ms),
        .heater_stuck = stuck_.is_triggered(),
        .no_rise = no_rise_.is_triggered(),
    };
}

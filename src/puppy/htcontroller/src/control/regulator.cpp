#include "regulator.hpp"
#include "permille.hpp"

#include <algorithm>

namespace {
/// ppm of full power to the output's per-mille, clamped to [0, PERMILLE_MAX].
constexpr uint16_t to_output(int64_t ppm) {
    return static_cast<uint16_t>(std::clamp<int64_t>(ppm * PERMILLE_MAX / Regulator::full_power_ppm, 0, PERMILLE_MAX));
}
} // namespace

void Regulator::start(uint32_t now_ms) {
    sum_milli_c_ = 0;
    count_ = 0;
    avg_milli_c_ = 0;
    avg_valid_ = false;
    output_ = 0;
    integral_ppm_ = 0;
    next_ms_ = now_ms + config_.period_ms;
    enabled_ = true;
}

void Regulator::stop() {
    enabled_ = false;
    output_ = 0;
    avg_valid_ = false;
    sum_milli_c_ = 0;
    count_ = 0;
    integral_ppm_ = 0;
}

void Regulator::sample(int32_t milli_c) {
    if (!enabled_) {
        return;
    }
    sum_milli_c_ += milli_c;
    ++count_;
}

void Regulator::track(uint16_t output) {
    if (!avg_valid_ || config_.ti_ms == 0 || config_.band_milli_k == 0) {
        return;
    }
    const int64_t integral = static_cast<int64_t>(output) * full_power_ppm / PERMILLE_MAX - p_ppm_;
    integral_ppm_ = static_cast<int32_t>(std::clamp<int64_t>(integral, integral_min, integral_max));
    output_ = to_output(p_ppm_ + integral_ppm_);
}

bool Regulator::update(uint32_t now_ms, int32_t setpoint_milli_c) {
    if (!enabled_) {
        return false;
    }
    // A tick is never scheduled more than one period ahead and the caller is never a period late. So a deadline
    // further than one period from now, in either direction, is a corrupted word. It is replaced by one period from
    // now. A deadline far in the future would freeze the output for up to 24 days. One far in the past would tick at
    // every window until the schedule catches up with the clock.
    const int32_t until_deadline = static_cast<int32_t>(next_ms_ - now_ms);
    const int32_t period = static_cast<int32_t>(config_.period_ms);
    if (until_deadline > period || until_deadline < -period) {
        next_ms_ = now_ms + config_.period_ms;
    }
    if (static_cast<int32_t>(now_ms - next_ms_) < 0) {
        return false;
    }
    next_ms_ += config_.period_ms; // from the schedule, not from now, so the loop's latency does not accumulate
    setpoint_milli_c = std::min(setpoint_milli_c, config_.setpoint_max_milli_c);

    // No valid reading in the whole period: nothing to solve from, so hold the heater off.
    if (count_ == 0) {
        avg_valid_ = false;
        output_ = 0;
        return true;
    }

    avg_milli_c_ = sum_milli_c_ / static_cast<int32_t>(count_);
    avg_valid_ = true;
    sum_milli_c_ = 0;
    count_ = 0;

    // Full power at or below the setpoint, falling linearly to nothing at setpoint + band.
    const int64_t band = config_.band_milli_k;
    const int64_t below_top = static_cast<int64_t>(setpoint_milli_c) + band - avg_milli_c_;
    if (config_.ti_ms == 0 || band == 0) {
        // The pure proportional band; band == 0 is on/off at the setpoint
        const int64_t permille = band == 0 ? (below_top > 0 ? PERMILLE_MAX : 0) : below_top * PERMILLE_MAX / band;
        output_ = static_cast<uint16_t>(std::clamp<int64_t>(permille, 0, PERMILLE_MAX));
        return true;
    }

    // PI. The band's proportional term, unclamped and in ppm: full power at the setpoint.
    p_ppm_ = below_top * full_power_ppm / band;
    const int64_t demand_ppm = p_ppm_ + integral_ppm_;
    if (demand_ppm > 0 && demand_ppm < full_power_ppm) {
        // Not saturated: integrate Kp * e * T / Ti, with e = setpoint - avg = below_top - band.
        const int64_t e_mk = below_top - band;
        const int64_t integral = integral_ppm_
            + (e_mk * full_power_ppm * static_cast<int64_t>(config_.period_ms))
                / (band * static_cast<int64_t>(config_.ti_ms));
        integral_ppm_ = static_cast<int32_t>(std::clamp<int64_t>(integral, integral_min, integral_max));
    }
    output_ = to_output(p_ppm_ + integral_ppm_);
    return true;
}

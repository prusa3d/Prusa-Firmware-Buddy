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

void Regulator::set_setpoint_milli_c(int32_t milli_c) {
    setpoint_milli_c_ = std::min(milli_c, config_.setpoint_max_milli_c);
}

void Regulator::sample(int32_t milli_c) {
    if (!enabled_) {
        return;
    }
    sum_milli_c_ += milli_c;
    ++count_;
}

void Regulator::track(uint16_t output) {
    if (!avg_valid_ || config_.ti_ms == 0 || band_milli_k_ == 0) {
        return;
    }
    const int64_t integral = static_cast<int64_t>(output) * full_power_ppm / PERMILLE_MAX - p_ppm_;
    integral_ppm_ = static_cast<int32_t>(std::clamp<int64_t>(integral, integral_min, integral_max));
    output_ = to_output(p_ppm_ + integral_ppm_);
}

bool Regulator::update(uint32_t now_ms) {
    if (!enabled_ || static_cast<int32_t>(now_ms - next_ms_) < 0) {
        return false;
    }
    next_ms_ += config_.period_ms; // from the schedule, not from now, so the loop's latency does not accumulate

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
    const int64_t band = band_milli_k_;
    const int64_t below_top = static_cast<int64_t>(setpoint_milli_c_) + band - avg_milli_c_;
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

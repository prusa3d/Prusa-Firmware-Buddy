#include "regulator.hpp"
#include "permille.hpp"

#include <algorithm>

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

void Regulator::sample() {
    if (const auto milli_c = sensor_->milli_celsius()) {
        sample(*milli_c);
    }
}

void Regulator::sample(int32_t milli_c) {
    if (!enabled_) {
        return;
    }
    sum_milli_c_ += milli_c;
    ++count_;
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
    const int64_t p_ppm = below_top * full_power_ppm / band;
    const int64_t demand_ppm = p_ppm + integral_ppm_;
    if (demand_ppm > 0 && demand_ppm < full_power_ppm) {
        // Not saturated: integrate Kp * e * T / Ti, with e = setpoint - avg = below_top - band.
        const int64_t e_mk = below_top - band;
        const int64_t integral = integral_ppm_
            + (e_mk * full_power_ppm * static_cast<int64_t>(config_.period_ms))
                / (band * static_cast<int64_t>(config_.ti_ms));
        integral_ppm_ = static_cast<int32_t>(std::clamp<int64_t>(integral, integral_min, integral_max));
    }
    const int64_t out_ppm = p_ppm + integral_ppm_;
    output_ = static_cast<uint16_t>(std::clamp<int64_t>(out_ppm * PERMILLE_MAX / full_power_ppm, 0, PERMILLE_MAX));
    return true;
}

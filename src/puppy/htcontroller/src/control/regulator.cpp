#include "regulator.hpp"

#include <algorithm>

void Regulator::start(uint32_t now_ms) {
    sum_milli_c_ = 0;
    count_ = 0;
    avg_milli_c_ = 0;
    avg_valid_ = false;
    output_ = 0;
    next_ms_ = now_ms + config_.period_ms;
    enabled_ = true;
}

void Regulator::stop() {
    enabled_ = false;
    output_ = 0;
    avg_valid_ = false;
    sum_milli_c_ = 0;
    count_ = 0;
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
    const int64_t headroom = int64_t { setpoint_milli_c_ } + band - avg_milli_c_; // milli-kelvin below the top of the band
    const int64_t permille = band == 0 ? (headroom > 0 ? PERMILLE_MAX : 0) : headroom * PERMILLE_MAX / band;
    output_ = static_cast<uint16_t>(std::clamp<int64_t>(permille, 0, PERMILLE_MAX));
    return true;
}

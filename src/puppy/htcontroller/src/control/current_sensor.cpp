#include "current_sensor.hpp"

#include <algorithm>
#include <config.hpp>

uint32_t CurrentSensor::raw_to_uv(uint16_t raw) const {
    // A dead reference reads VDDA 0, which would hide the rail current from the stuck-heater cut and the over-current
    // trip. The upper bound of the VDDA window keeps them working, and errs high.
    const uint32_t vdda_mv = *vdda_mv_ > 0 ? *vdda_mv_ : htcontroller::config::vdda_max_mv;
    return static_cast<uint32_t>((static_cast<uint64_t>(raw) * vdda_mv * 1000ULL) / htcontroller::config::adc_full_scale);
}

int32_t CurrentSensor::uv_to_ma(int64_t uv) const {
    // Scale up before dividing, so the calibrated sense chain keeps its full resolution.
    return static_cast<int32_t>(uv * 1000 / static_cast<int64_t>(config_.uv_per_a));
}

void CurrentSensor::update(uint16_t duty_permille) {
    raw_ = *raw_source_;
    const uint32_t uv = raw_to_uv(raw_);

    // A baseline whose copies disagree is dropped: is_zeroed() turns false before any caller reads it, see the
    // class comment
    if (zeroed_ && !zero_uv_.consistent()) {
        ++baseline_resets_;
        invalidate_baseline();
    }

    // Track the baseline while the heater is off, freeze it while it runs. The clamp bounds a flipped count to
    // one settle time.
    settle_windows_ = std::min(settle_windows_, config_.rezero_settle_windows);
    if (settle_windows_ > 0) {
        --settle_windows_;
    }
    if (duty_permille == 0 && settle_windows_ == 0) {
        if (!zeroed_) {
            zero_uv_.set(uv);
            zeroed_ = true;
        } else {
            // Slow first-order follow. The fans' draw steps on a duty change and settles over about a second;
            // tracking that in one window would make a transient the new baseline, and the baseline is subtracted
            // from every heater reading afterwards.
            zero_uv_.set((zero_uv_.value() * 7U + uv) / 8U);
        }
    }

    const uint32_t zero_uv = zero_uv_.value();
    rail_ma_ = uv_to_ma(uv);
    rail_max_ma_ = uv_to_ma(raw_to_uv(*max_source_));
    baseline_ma_ = uv_to_ma(zero_uv);
    heater_ma_ = uv_to_ma(static_cast<int64_t>(uv) - zero_uv);
    min_ma_ = uv_to_ma(static_cast<int64_t>(raw_to_uv(*min_source_)) - zero_uv);
    max_ma_ = uv_to_ma(static_cast<int64_t>(raw_to_uv(*max_source_)) - zero_uv);
}

void CurrentSensor::invalidate_baseline() {
    zeroed_ = false;
    settle_windows_ = config_.rezero_settle_windows;
}

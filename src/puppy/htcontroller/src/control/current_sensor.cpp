#include "current_sensor.hpp"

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

    // Track the baseline while the heater is off, freeze it while it runs.
    if (settle_windows_ > 0) {
        --settle_windows_;
    }
    if (duty_permille == 0 && settle_windows_ == 0) {
        if (!zeroed_) {
            zero_uv_ = uv;
            zeroed_ = true;
        } else {
            // Slow first-order follow. The fans' draw steps on a duty change and settles over about a second;
            // tracking that in one window would make a transient the new baseline, and the baseline is subtracted
            // from every heater reading afterwards.
            zero_uv_ = (zero_uv_ * 7U + uv) / 8U;
        }
    }

    rail_ma_ = uv_to_ma(uv);
    baseline_ma_ = uv_to_ma(zero_uv_);
    heater_ma_ = uv_to_ma(static_cast<int64_t>(uv) - zero_uv_);
    min_ma_ = uv_to_ma(static_cast<int64_t>(raw_to_uv(*min_source_)) - zero_uv_);
    max_ma_ = uv_to_ma(static_cast<int64_t>(raw_to_uv(*max_source_)) - zero_uv_);
}

void CurrentSensor::fans_changed() {
    zeroed_ = false;
    settle_windows_ = config_.rezero_settle_windows;
}

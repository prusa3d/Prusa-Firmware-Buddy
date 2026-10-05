#pragma once

#include <cstdint>

struct ShuntConfig {
    uint32_t uv_per_a; // shunt resistance x amplifier gain
    uint32_t rail_mv; // assumed; this board has no rail voltage sense
};

/// Shunt + high-side sense amplifier + unity buffer -> one ADC channel.
///
/// The shunt sits upstream of the fan supplies as well as the heater, so every reading carries the fans' draw too.
/// That is why there are two numbers rather than one: rail_ma() is everything past the ideal-diode FET and is what a
/// clamp meter would show, while heater_ma() subtracts a baseline tracked while the heater is off. The limiter
/// regulates on the second; a human compares the first.
///
/// The baseline is whatever flows at zero heater duty, so it cancels the fans only when they already run as they
/// will while heating. The control loop has to bring the fans to their heating speed and give the baseline a few
/// windows to settle before the first non-zero heater duty.
class CurrentSensor final {
public:
    constexpr CurrentSensor(const uint16_t *raw_source, const uint16_t *min_source, const uint16_t *max_source,
        const uint32_t *vdda_mv, const ShuntConfig &config)
        : raw_source_(raw_source)
        , min_source_(min_source)
        , max_source_(max_source)
        , vdda_mv_(vdda_mv)
        , config_(config) {}

    /// Once per control window, with the heater duty that window ran at.
    void update(uint16_t duty_permille);

    [[nodiscard]] int32_t heater_ma() const { return heater_ma_; }
    [[nodiscard]] int32_t heater_min_ma() const { return min_ma_; }
    [[nodiscard]] int32_t heater_max_ma() const { return max_ma_; }
    [[nodiscard]] int32_t rail_ma() const { return rail_ma_; }
    [[nodiscard]] int32_t baseline_ma() const { return baseline_ma_; }
    [[nodiscard]] uint16_t raw() const { return raw_; }
    [[nodiscard]] bool is_zeroed() const { return zeroed_; }

private:
    [[nodiscard]] uint32_t raw_to_uv(uint16_t raw) const;
    [[nodiscard]] int32_t uv_to_ma(int64_t uv) const;

    const uint16_t *raw_source_;
    const uint16_t *min_source_;
    const uint16_t *max_source_;
    const uint32_t *vdda_mv_;
    ShuntConfig config_;

    uint32_t zero_uv_ { 0 };
    bool zeroed_ { false };
    uint16_t raw_ { 0 };
    int32_t heater_ma_ { 0 };
    int32_t min_ma_ { 0 };
    int32_t max_ma_ { 0 };
    int32_t rail_ma_ { 0 };
    int32_t baseline_ma_ { 0 };
};

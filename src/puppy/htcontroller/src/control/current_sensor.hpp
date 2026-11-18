#pragma once

#include <cstdint>
#include <safety/redundant.hpp>

struct ShuntConfig {
    uint32_t uv_per_a; // shunt resistance x amplifier gain
    uint32_t rail_mv; // assumed; this board has no rail voltage sense
    // after invalidate_baseline(), this many windows pass before a baseline is captured again
    uint16_t rezero_settle_windows;

    bool operator==(const ShuntConfig &) const = default;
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
///
/// The baseline is the fans' draw at the duty they had when the heater last sat at 0. A fan duty change while the
/// heater runs makes it wrong by up to the fans' whole draw, in either direction. The caller reports the change with
/// invalidate_baseline(). The baseline then counts as missing: is_zeroed() is false, the limiter holds its ceiling
/// and the plausibility checks stand down. A new baseline is captured at the first window at duty 0 once the fans'
/// draw has settled. The caller has to provide that window.
///
/// The baseline is kept in a redundant store (safety/redundant.hpp). It is subtracted from every heater reading, so a
/// flipped bit could make the heater read lighter than it is, and the limiter would raise the duty. A baseline whose
/// copies disagree is dropped as after a fan change: the heater pauses and a new one is measured.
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

    /// What flows at zero heater duty is about to change (a fan duty, the rail coming up): the baseline is stale
    /// until re-captured
    void invalidate_baseline();

    [[nodiscard]] int32_t heater_ma() const { return heater_ma_; }
    [[nodiscard]] int32_t heater_min_ma() const { return min_ma_; }
    [[nodiscard]] int32_t heater_max_ma() const { return max_ma_; }
    [[nodiscard]] int32_t rail_ma() const { return rail_ma_; }
    [[nodiscard]] int32_t rail_max_ma() const { return rail_max_ma_; } ///< the window's highest sample, uncorrected
    [[nodiscard]] int32_t baseline_ma() const { return baseline_ma_; }
    [[nodiscard]] uint16_t raw() const { return raw_; }
    [[nodiscard]] bool is_zeroed() const { return zeroed_; }
    /// What this object was built with, for the binding check of the control loop
    [[nodiscard]] const uint16_t *raw_source() const { return raw_source_; }
    [[nodiscard]] const uint16_t *min_source() const { return min_source_; }
    [[nodiscard]] const uint16_t *max_source() const { return max_source_; }
    [[nodiscard]] const uint32_t *vdda_source() const { return vdda_mv_; }
    [[nodiscard]] const ShuntConfig &config() const { return config_; }
    /// How many times the baseline was dropped because its two copies disagreed. Should stay 0.
    [[nodiscard]] uint16_t baseline_resets() const { return baseline_resets_; }

private:
    [[nodiscard]] uint32_t raw_to_uv(uint16_t raw) const;
    [[nodiscard]] int32_t uv_to_ma(int64_t uv) const;

    const uint16_t *raw_source_;
    const uint16_t *min_source_;
    const uint16_t *max_source_;
    const uint32_t *vdda_mv_;
    ShuntConfig config_;

    safety::Redundant<uint32_t> zero_uv_;
    bool zeroed_ { false };
    uint16_t settle_windows_ { 0 }; // windows left before the baseline may be captured again
    uint16_t baseline_resets_ { 0 };
    uint16_t raw_ { 0 };
    int32_t heater_ma_ { 0 };
    int32_t min_ma_ { 0 };
    int32_t max_ma_ { 0 };
    int32_t rail_ma_ { 0 };
    int32_t rail_max_ma_ { 0 };
    int32_t baseline_ma_ { 0 };
};

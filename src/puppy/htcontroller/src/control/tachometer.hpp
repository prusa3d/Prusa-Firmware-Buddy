#pragma once

#include <cstdint>

struct TachometerConfig {
    uint32_t pulses_per_rev;
    uint32_t tick_hz; ///< the capture timebase
    uint32_t holdoff_us; ///< an edge this close to the last accepted one is rejected, see on_capture_isr()
    uint32_t stale_ms; ///< no accepted edge for this long == stopped
};

/// Fan tachometer on a timer input-capture channel.
///
/// Measures the period between edges, which gives sub-rpm resolution. A 50 ms pulse count would step in 600 rpm.
///
/// holdoff_us is a holdoff, not a filter: a rejected edge does not move the reference. Otherwise a ringing line
/// reads 0 rpm.
///
/// stale_ms must be shorter than one counter wrap. An edge later than stale_ms starts a new reference, and update()
/// reports the fan stopped.
///
/// on_capture_isr() runs in the capture ISR. update() runs in the control loop, with the capture interrupt masked by
/// the caller.
class Tachometer final {
public:
    /// Keeps a reference to the config, which must outlive the tachometer. The holdoff rounds up to whole ticks.
    explicit constexpr Tachometer(const TachometerConfig &config)
        : config_(config)
        , holdoff_ticks_((config.holdoff_us * config.tick_hz + 999'999) / 1'000'000) {}

    /// ISR side, one call per captured edge with the capture register and the current tick.
    void on_capture_isr(uint16_t capture, uint32_t now_ms);

    /// Loop side, once per control window, with the capture interrupt masked.
    void update(uint32_t now_ms);

    [[nodiscard]] uint32_t rpm() const { return rpm_; }
    [[nodiscard]] constexpr const TachometerConfig &config() const { return config_; }
    [[nodiscard]] uint32_t edges() const { return edges_; }
    /// Edges too close together to be a real period. Should stay 0; a rising count means the line is glitching.
    [[nodiscard]] uint32_t rejects() const { return rejects_; }

private:
    const TachometerConfig &config_;
    const uint32_t holdoff_ticks_;

    volatile uint16_t last_capture_ { 0 };
    volatile bool have_last_ { false };
    volatile uint32_t period_sum_ { 0 };
    volatile uint16_t period_count_ { 0 };
    volatile uint32_t last_edge_ms_ { 0 };
    volatile uint32_t edges_ { 0 };
    volatile uint32_t rejects_ { 0 };

    uint32_t rpm_ { 0 };
};

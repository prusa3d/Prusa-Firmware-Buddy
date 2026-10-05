#pragma once

#include <cstddef>
#include <cstdint>
#include <stm32g0xx_hal.h>

namespace hal {

/// Timer-triggered scan into a circular DMA buffer, folded continuously into per-slot accumulators.
///
/// The slot list is literal rather than generated so the INTERLEAVE is visible: the current channel appears several
/// times, spread between the slow ones, which spreads its conversions across a whole PWM period instead of bunching
/// them at one phase. Averaging then cancels ripple rather than sampling one corner of it repeatedly.
///
/// The trigger cannot be phase-locked to the heater PWM on this part (its timer has no TRGO), and that is fine:
/// locking to one instant of a partially-filtered ripple turns the ripple into a duty-dependent BIAS the limiter
/// feeds back on. ELDEV-584 measured a 5 Hz limit cycle doing exactly that and ended up dithering deliberately.
class AdcScanner final {
public:
    static constexpr uint8_t max_slots = 8;

    struct Slot {
        uint32_t adc_channel;
        uint32_t sampling; ///< ADC_SAMPLINGTIME_COMMON_1 or _2
    };

    struct Config {
        const Slot *slots;
        uint8_t slot_count; ///< at most max_slots
        uint32_t sampling_common_1;
        uint32_t sampling_common_2;
        TIM_HandleTypeDef *trigger_timer;
        uint32_t sample_rate_hz;
        uint32_t vrefint_cal_mv; ///< 3.0 V on this family, NOT the F4's 3.3
        uint8_t vrefint_slot;
    };

    /// The buffer belongs to the board, so its size is a board decision and this class stays allocation-free.
    constexpr AdcScanner(uint16_t *buffer, uint16_t scans, const Config &config)
        : buffer_(buffer)
        , scans_(scans)
        , config_(config) {}

    void setup();
    /// Folds whatever DMA has delivered since the last call. Cheap; call it as often as the loop goes round.
    void loop();

    /// Closes the accumulator into the published raws below and starts a new window.
    void close_window();

    /// Averaged counts for one slot, and for every slot carrying the channel of a given slot (that is the
    /// oversampled one). Addressed by slot, not channel, so the pointer is a constant expression: the sensors reading
    /// it are constant-initialised and no constructor runs at boot.
    [[nodiscard]] constexpr const uint16_t *raw_slot(uint8_t slot) const { return &raw_[slot]; }
    [[nodiscard]] constexpr const uint16_t *channel_raw_ptr(uint8_t slot) const { return &channel_raw_[slot]; }

    /// Per-conversion extremes over the window for the channel of a slot. NOT switching peaks: the sense chain is
    /// filtered far slower than the PWM, so by the time current reaches the ADC it is already averaged and these sit
    /// close to the mean. The spread is still worth watching -- it reads out how well the input bank holds the rail up.
    [[nodiscard]] constexpr const uint16_t *channel_min_ptr(uint8_t slot) const { return &channel_min_[slot]; }
    [[nodiscard]] constexpr const uint16_t *channel_max_ptr(uint8_t slot) const { return &channel_max_[slot]; }

    [[nodiscard]] uint32_t vdda_mv() const { return vdda_mv_; }
    [[nodiscard]] constexpr const uint32_t *vdda_mv_ptr() const { return &vdda_mv_; }
    [[nodiscard]] uint32_t samples() const { return samples_; }
    [[nodiscard]] uint32_t window_ms() const { return window_ms_; }
    /// Near-overrun count, NOT proof of integrity: the cursor is modulo the buffer with no generation counter, so a
    /// complete lap while the loop is blocked can come back as a small pending count and go unseen. Non-zero means
    /// samples were lost; zero only means no lap was caught. The per-window sample count is the stronger check.
    [[nodiscard]] uint32_t overruns() const { return overruns_; }

private:
    [[nodiscard]] uint16_t dma_write_scan() const;

    uint16_t *buffer_;
    uint16_t scans_;
    Config config_;

    ADC_HandleTypeDef adc_ {};
    DMA_HandleTypeDef dma_ {};

    uint32_t read_scan_ { 0 };
    uint32_t acc_scans_ { 0 };
    uint32_t acc_sum_[max_slots] {};
    uint16_t acc_min_[max_slots] {};
    uint16_t acc_max_[max_slots] {};
    uint32_t overruns_ { 0 };

    uint16_t raw_[max_slots] {};
    uint16_t channel_raw_[max_slots] {};
    uint16_t channel_min_[max_slots] {};
    uint16_t channel_max_[max_slots] {};
    uint32_t samples_ { 0 };
    uint32_t window_ms_ { 0 };
    uint32_t vdda_mv_ { 3300 };
};

namespace adc {
    /// Analog pins and the TIM6 trigger timer (peripherals::htim6). Call once before AdcScanner::setup().
    void init_peripherals();
} // namespace adc

} // namespace hal

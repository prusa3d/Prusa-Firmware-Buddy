#include "hal_adc.hpp"

#include "config.hpp"
#include "hal.hpp"

#include <bsod.h>
#include <device/peripherals.hpp>

#include <algorithm>

namespace hal {

namespace peripherals {
    TIM_HandleTypeDef htim6;
} // namespace peripherals

void AdcScanner::setup() {
    // Every per-slot array is sized for max_slots; the count is a runtime value only because the slot list is.
    release_assert(config_.slot_count <= max_slots);

    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_ADC_CLK_ENABLE();

    dma_.Instance = DMA1_Channel1;
    dma_.Init.Request = DMA_REQUEST_ADC1;
    dma_.Init.Direction = DMA_PERIPH_TO_MEMORY;
    dma_.Init.PeriphInc = DMA_PINC_DISABLE;
    dma_.Init.MemInc = DMA_MINC_ENABLE;
    dma_.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    dma_.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    dma_.Init.Mode = DMA_CIRCULAR;
    dma_.Init.Priority = DMA_PRIORITY_HIGH;
    check(HAL_DMA_Init(&dma_));
    __HAL_LINKDMA(&adc_, DMA_Handle, dma_);

    adc_.Instance = ADC1;
    adc_.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4; // 16 MHz; the part's ceiling is 35
    adc_.Init.Resolution = ADC_RESOLUTION_12B;
    adc_.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    // The FULLY CONFIGURABLE sequencer: any rank order, and a channel may repeat. The fixed sequencer walks channels
    // in hardware order and cannot repeat one, which would make the interleave of the slot list impossible.
    adc_.Init.ScanConvMode = ADC_SCAN_ENABLE;
    adc_.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    adc_.Init.LowPowerAutoWait = DISABLE;
    adc_.Init.LowPowerAutoPowerOff = DISABLE;
    adc_.Init.ContinuousConvMode = DISABLE;
    adc_.Init.NbrOfConversion = config_.slot_count;
    adc_.Init.DiscontinuousConvMode = DISABLE;
    adc_.Init.ExternalTrigConv = ADC_EXTERNALTRIG_T6_TRGO;
    adc_.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
    adc_.Init.DMAContinuousRequests = ENABLE;
    // Overwrite, not preserve: if the fold loop falls behind we want the newest data and a countable overrun, not a
    // stalled ADC leaving the limiter regulating on a frozen reading.
    adc_.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
    adc_.Init.SamplingTimeCommon1 = config_.sampling_common_1;
    adc_.Init.SamplingTimeCommon2 = config_.sampling_common_2;
    adc_.Init.TriggerFrequencyMode = ADC_TRIGGER_FREQ_HIGH;
    adc_.Init.OversamplingMode = DISABLE;
    check(HAL_ADC_Init(&adc_));

    // Not optional on this family: without it the offset is tens of counts, which on the current channel is hundreds
    // of milliamps. Must run with the ADC disabled, which is where we are.
    check(HAL_ADCEx_Calibration_Start(&adc_));

    static constexpr uint32_t ranks[max_slots] = { ADC_REGULAR_RANK_1, ADC_REGULAR_RANK_2, ADC_REGULAR_RANK_3,
        ADC_REGULAR_RANK_4, ADC_REGULAR_RANK_5, ADC_REGULAR_RANK_6, ADC_REGULAR_RANK_7, ADC_REGULAR_RANK_8 };
    for (uint8_t i = 0; i < config_.slot_count; ++i) {
        ADC_ChannelConfTypeDef c {};
        c.Channel = config_.slots[i].adc_channel;
        c.Rank = ranks[i];
        c.SamplingTime = config_.slots[i].sampling;
        check(HAL_ADC_ConfigChannel(&adc_, &c));
    }

    start_dma();
    check(HAL_TIM_Base_Start(config_.trigger_timer));
}

void AdcScanner::start_dma() {
    check(HAL_ADC_Start_DMA(&adc_, reinterpret_cast<uint32_t *>(buffer_),
        static_cast<uint32_t>(scans_) * config_.slot_count));
}

void AdcScanner::clear_window() {
    acc_scans_ = 0;
    std::ranges::fill(acc_sum_, 0);
}

uint16_t AdcScanner::dma_write_scan() const {
    const uint32_t total = static_cast<uint32_t>(scans_) * config_.slot_count;
    const uint32_t remaining = __HAL_DMA_GET_COUNTER(&dma_); // counts DOWN the transfers left
    const uint32_t written = total - std::min(remaining, total);
    return static_cast<uint16_t>(written / config_.slot_count);
}

bool AdcScanner::realign_after_overrun() {
    if (!__HAL_ADC_GET_FLAG(&adc_, ADC_FLAG_OVR)) {
        return false;
    }
    // Everything in the buffer after the lost conversion is in an unknown slot order: drop it all and realign.
    // The trigger timer keeps running; the next scan starts the sequence at rank 1 with the DMA at index 0.
    dma_restarts_++;
    check(HAL_ADC_Stop_DMA(&adc_));
    read_scan_ = 0;
    clear_window();
    start_dma();
    return true;
}

void AdcScanner::loop() {
    if (realign_after_overrun()) {
        return;
    }

    const uint32_t write_scan = dma_write_scan();
    uint32_t pending = (write_scan + scans_ - read_scan_) % scans_;
    if (pending == 0) {
        return;
    }
    if (pending > (static_cast<uint32_t>(scans_) * 3U) / 4U) {
        fold_lags_++;
    }

    while (pending-- > 0) {
        const uint16_t *scan = &buffer_[static_cast<uint32_t>(read_scan_) * config_.slot_count];
        for (uint8_t i = 0; i < config_.slot_count; ++i) {
            const uint16_t v = scan[i];
            acc_sum_[i] += v;
            if (acc_scans_ == 0 || v < acc_min_[i]) {
                acc_min_[i] = v;
            }
            if (acc_scans_ == 0 || v > acc_max_[i]) {
                acc_max_[i] = v;
            }
        }
        acc_scans_++;
        read_scan_ = (read_scan_ + 1U) % scans_;
    }

    // An overrun that landed after the test above has put samples of unknown slot order into the fold; this test
    // drops them before close_window() can publish them.
    realign_after_overrun();
}

void AdcScanner::close_window() {
    samples_ = acc_scans_;
    // The window's REAL span, from the sample count not a nominal tick: a window that absorbed a backlog covers more
    // time, and integrating energy over the nominal figure under-counts it.
    window_ms_ = (acc_scans_ * 1000U) / config_.sample_rate_hz;

    if (acc_scans_ > 0) {
        for (uint8_t i = 0; i < config_.slot_count; ++i) {
            raw_[i] = static_cast<uint16_t>(acc_sum_[i] / acc_scans_);
        }
        const uint16_t vref = raw_[config_.vrefint_slot];
        // VDDA = cal_mv * VREFINT_CAL / measured. cal_mv is 3.0 V on this family. The 3.3 used by the part this
        // design came from would scale every voltage 10 % high. A reference that reads 0 gives VDDA 0, which the
        // reference check rejects. The current conversion then uses the upper bound instead.
        vdda_mv_ = vref > 0 ? (config_.vrefint_cal_mv * static_cast<uint32_t>(*VREFINT_CAL_ADDR)) / vref : 0;
    }

    // Per-channel means and extremes, so an oversampled channel reads as one number.
    for (uint8_t i = 0; i < config_.slot_count; ++i) {
        uint32_t sum = 0;
        uint8_t n = 0;
        uint16_t lo = 0xFFFF, hi = 0;
        for (uint8_t j = 0; j < config_.slot_count; ++j) {
            if (config_.slots[j].adc_channel == config_.slots[i].adc_channel) {
                sum += raw_[j];
                ++n;
                if (acc_min_[j] < lo) {
                    lo = acc_min_[j];
                }
                if (acc_max_[j] > hi) {
                    hi = acc_max_[j];
                }
            }
        }
        channel_raw_[i] = n ? static_cast<uint16_t>(sum / n) : 0;
        // A window without scans, e.g. all dropped by a realign, has no extremes of its own. The accumulators
        // still hold those of the dropped scans, so report the held mean instead.
        const bool has_extremes = acc_scans_ > 0 && n > 0;
        channel_min_[i] = has_extremes ? lo : channel_raw_[i];
        channel_max_[i] = has_extremes ? hi : channel_raw_[i];
    }

    clear_window();
}

void adc::init_peripherals() {
    using namespace htcontroller::config;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    GPIO_InitTypeDef init {};
    init.Mode = GPIO_MODE_ANALOG;
    init.Pull = GPIO_NOPULL;
    init.Pin = A_NTC_HEATER_Pin | A_NTC_AMBIENT_Pin;
    HAL_GPIO_Init(GPIOA, &init);
    init.Pin = A_NTC_CHAMBER_Pin | A_HEATER_CURRENT_Pin;
    HAL_GPIO_Init(GPIOB, &init);

    // The scan trigger: TRGO on every update
    __HAL_RCC_TIM6_CLK_ENABLE();
    TIM_HandleTypeDef &h = peripherals::htim6;
    h.Instance = TIM6;
    h.Init.Prescaler = adc_trig_psc;
    h.Init.CounterMode = TIM_COUNTERMODE_UP;
    h.Init.Period = adc_trig_arr;
    h.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    h.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    check(HAL_TIM_Base_Init(&h));
    TIM_MasterConfigTypeDef master {};
    master.MasterOutputTrigger = TIM_TRGO_UPDATE;
    master.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
    check(HAL_TIMEx_MasterConfigSynchronization(&h, &master));
}

} // namespace hal

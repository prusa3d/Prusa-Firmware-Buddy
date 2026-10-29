#include "hal_fan.hpp"

#include "config.hpp"
#include "hal.hpp"

#include <algorithm>
#include <device/peripherals.hpp>

namespace hal {

namespace peripherals {
    TIM_HandleTypeDef htim3;
} // namespace peripherals

namespace {
    using namespace htcontroller::config;

    constexpr TachometerConfig tach_config { tach_pulses_per_rev, tach_tick_hz, tach_holdoff_us, tach_stale_ms };
    // By fan index: fan 0 captures on TIM15_CH2 (PC2), fan 1 on TIM15_CH1 (PC1)
    constinit Tachometer tachometers[] { Tachometer(tach_config), Tachometer(tach_config) };
} // namespace

void Fan::setup() {
    supply_.setup_output(); // parked inactive: no air until asked
    pwm_.setup();
}

void Fan::set_duty(uint16_t permille) {
    supply_.write(permille > 0);
    pwm_.set(permille);
}

// The capture interrupt is masked, not disabled: an edge that lands meanwhile still sets its flag and is served the
// moment the mask lifts.
void Fan::loop(uint32_t now_ms) {
    const uint32_t dier = TIM15->DIER;
    TIM15->DIER = 0;
    tacho_.update(now_ms);
    TIM15->DIER = dier;
}

void fan::init_timer() {
    using namespace htcontroller::config;

    __HAL_RCC_TIM3_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    TIM_HandleTypeDef &h = peripherals::htim3;
    h.Instance = TIM3;
    h.Init.Prescaler = fan_pwm_psc;
    h.Init.CounterMode = TIM_COUNTERMODE_UP;
    h.Init.Period = fan_pwm_arr;
    h.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    h.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    check(HAL_TIM_PWM_Init(&h));
}

void fan::init_tachometer() {
    using namespace htcontroller::config;

    __HAL_RCC_TIM15_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    // No internal pull-up: the board pulls the open-collector tacho lines up itself
    GPIO_InitTypeDef init {};
    init.Pin = FAN_HEATER_0_TACH_Pin | FAN_HEATER_1_TACH_Pin;
    init.Mode = GPIO_MODE_AF_PP;
    init.Pull = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_FREQ_LOW;
    init.Alternate = GPIO_AF2_TIM15;
    HAL_GPIO_Init(GPIOC, &init);

    // Free-running 16-bit counter; one wrap is handled by the tachometer's 16-bit subtraction
    TIM15->PSC = tach_psc;
    TIM15->ARR = 0xFFFF;
    // Both channels capture their own input, with the timer's digital filter, every edge
    constexpr uint32_t capture_own_input = 0b01;
    TIM15->CCMR1 = (capture_own_input << TIM_CCMR1_CC1S_Pos) | (tach_filter << TIM_CCMR1_IC1F_Pos)
        | (capture_own_input << TIM_CCMR1_CC2S_Pos) | (tach_filter << TIM_CCMR1_IC2F_Pos);
    // Falling edge: the tacho is an open-collector pull-down inside the fan
    TIM15->CCER = TIM_CCER_CC1E | TIM_CCER_CC1P | TIM_CCER_CC2E | TIM_CCER_CC2P;
    TIM15->EGR = TIM_EGR_UG;
    TIM15->SR = 0;
    TIM15->DIER = TIM_DIER_CC1IE | TIM_DIER_CC2IE;
    TIM15->CR1 = TIM_CR1_CEN;

    HAL_NVIC_SetPriority(TIM15_IRQn, ISR_PRIORITY_DEFAULT, 0);
    HAL_NVIC_EnableIRQ(TIM15_IRQn);
}

Tachometer &fan::tachometer(size_t fan) {
    return tachometers[fan];
}

bool fan::tachometers_bound() {
    return std::ranges::all_of(tachometers, [](const Tachometer &t) { return &t.config() == &tach_config; });
}

} // namespace hal

extern "C" void TIM15_IRQHandler() {
    const uint32_t sr = TIM15->SR;
    const uint32_t now_ms = HAL_GetTick();
    // Reading the capture register clears its flag
    if (sr & TIM_SR_CC1IF) {
        hal::tachometers[1].on_capture_isr(static_cast<uint16_t>(TIM15->CCR1), now_ms);
    }
    if (sr & TIM_SR_CC2IF) {
        hal::tachometers[0].on_capture_isr(static_cast<uint16_t>(TIM15->CCR2), now_ms);
    }
}

#include "hal_fan.hpp"

#include "config.hpp"
#include "hal.hpp"

#include <device/peripherals.hpp>

namespace hal {

namespace peripherals {
    TIM_HandleTypeDef htim3;
} // namespace peripherals

void Fan::setup() {
    supply_.setup_output(); // parked inactive: no air until asked
    pwm_.setup();
}

void Fan::set_duty(uint16_t permille) {
    supply_.write(permille > 0);
    pwm_.set(permille);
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

} // namespace hal

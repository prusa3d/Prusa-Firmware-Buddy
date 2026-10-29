#include "hal_pwm.hpp"

#include "hal.hpp"

#include <control/permille.hpp>

namespace hal {

void PwmOutput::configure() {
    GPIO_InitTypeDef init {};

    // The inactive level is the opposite of the channel's active polarity, and the pin holds it until the timer
    // takes over.
    HAL_GPIO_WritePin(port_, pin_, polarity_ == TIM_OCPOLARITY_LOW ? GPIO_PIN_SET : GPIO_PIN_RESET);
    init.Pin = pin_;
    init.Mode = GPIO_MODE_OUTPUT_PP;
    init.Pull = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(port_, &init);

    init.Mode = GPIO_MODE_AF_PP;
    init.Alternate = af_;
    HAL_GPIO_Init(port_, &init);

    TIM_OC_InitTypeDef oc {};
    oc.OCMode = TIM_OCMODE_PWM1;
    oc.Pulse = 0;
    oc.OCPolarity = polarity_;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    check(HAL_TIM_PWM_ConfigChannel(timer_, &oc, channel_));
}

void PwmOutput::start() {
    check(HAL_TIM_PWM_Start(timer_, channel_));
    set(0);
}

void PwmOutput::set(uint16_t permille) {
    if (permille > PERMILLE_MAX) {
        permille = PERMILLE_MAX;
    }
    permille_ = permille;

    // The +1 matters: a period is ARR+1 counts, so scaling by ARR alone can never reach 100 %.
    const uint32_t full = __HAL_TIM_GET_AUTORELOAD(timer_) + 1U;
    __HAL_TIM_SET_COMPARE(timer_, channel_, (full * permille) / PERMILLE_MAX);
}

} // namespace hal

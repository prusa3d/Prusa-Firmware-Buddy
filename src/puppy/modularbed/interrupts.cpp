#include <device/cmsis.h>
#include <device/hal.h>
#include <modbus/puppy_rs485.hpp>

extern "C" {

void USART1_IRQHandler() {
    ::modbus::puppy_rs485::usart_isr();
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim) {
    if (htim->Instance == TIM1) {
        HAL_IncTick();
    }
}
}

#include "HAL_RS485.hpp"

#include <PuppyConfig.hpp>
#include <bsod/bsod.h>
#include <buddy/priorities_config.h>
#include <modbus/puppy_rs485.hpp>
#include <puppy_shared/gpio_pin.hpp>
#include <stm32g0xx_hal.h>

namespace hal::RS485Driver {

bool Init(uint8_t modbusAddress) {
    GPIO_InitTypeDef GPIO_InitStruct {};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();

    GPIO_InitStruct.Pin = GPIO_PIN_9 | GPIO_PIN_10;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = GPIO_AF1_USART1;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    // The driver-enable pin is driven by software
    GPIO_InitStruct.Pin = RS485_DE_SIGNAL_GPIO_PIN;
    GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = 0;
    HAL_GPIO_WritePin(RS485_DE_SIGNAL_GPIO_PORT, RS485_DE_SIGNAL_GPIO_PIN, GPIO_PIN_RESET);
    HAL_GPIO_Init(RS485_DE_SIGNAL_GPIO_PORT, &GPIO_InitStruct);

    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    RCC_PeriphCLKInitTypeDef PeriphClkInit {};
    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART1;
    PeriphClkInit.Usart1ClockSelection = RCC_USART1CLKSOURCE_PCLK1;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK) {
        bsod_system();
    }

    UART_HandleTypeDef huart {};
    huart.Instance = USART1;
    huart.Init.BaudRate = ::modbus::puppy_rs485::baud_rate;
    huart.Init.WordLength = UART_WORDLENGTH_8B;
    huart.Init.StopBits = UART_STOPBITS_1;
    huart.Init.Parity = UART_PARITY_NONE;
    huart.Init.Mode = UART_MODE_TX_RX;
    huart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart.Init.OverSampling = UART_OVERSAMPLING_16;
    huart.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    huart.Init.ClockPrescaler = UART_PRESCALER_DIV1;
    huart.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&huart) != HAL_OK) {
        return false;
    }

    HAL_NVIC_SetPriority(USART1_IRQn, ISR_PRIORITY_RS485, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);

    ::modbus::puppy_rs485::init({
        .de = GPIOPin { RS485_DE_SIGNAL_GPIO_PORT, RS485_DE_SIGNAL_GPIO_PIN },
        .address = modbusAddress,
    });
    return true;
}

void USART_IRQHandler() {
    ::modbus::puppy_rs485::usart_isr();
}

} // namespace hal::RS485Driver

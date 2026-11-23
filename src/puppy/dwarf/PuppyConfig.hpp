#pragma once
#include <stdint.h>
#include <stddef.h>
#include "device/hal.h"

//***********************
//*** RS485 configuration

inline constexpr size_t RS485_BUFFER_SIZE = 256; // Modbus specification needs 256 Bytes

#define RS485_DE_SIGNAL_GPIO_PORT GPIOA
#define RS485_DE_SIGNAL_GPIO_PIN  GPIO_PIN_12
// PA12 is USART1_DE, so the USART raises the pin for exactly the transmission
inline constexpr bool RS485_USART_DRIVES_DE = true;

//***********************
//*** Modbus configuration
inline constexpr int32_t MODBUS_WATCHDOG_TIMEOUT = 30000;
inline constexpr auto MODBUS_FIFO_MAX_COUNT = 31; // Same value as MODBUS_FIFO_LEN defined in fifo_coder.hpp, maximal value allowed by Modbus specification is 31

//*******************************
//*** Safety checks configuration

static constexpr bool ENABLE_HEATER_CURRENT_CHECKS = true;
static constexpr float MAX_HEATER_CURRENT_A = 2.0f;

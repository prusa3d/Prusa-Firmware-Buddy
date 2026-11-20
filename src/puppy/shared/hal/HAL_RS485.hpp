/// @file
#pragma once

#include <cstdint>

/// Board setup of the puppy bus USART for the shared driver in <modbus/puppy_rs485.hpp>:
/// USART1, DMA1 channels 2 (RX) and 3 (TX), the driver-enable pin from PuppyConfig.hpp.
namespace hal::RS485Driver {

bool Init(uint8_t modbusAddress);
void USART_IRQHandler();

} // namespace hal::RS485Driver

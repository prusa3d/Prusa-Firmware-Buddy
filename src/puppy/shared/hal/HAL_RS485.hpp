/// @file
#pragma once

/// Board setup of the puppy bus USART for the shared driver in <modbus/puppy_rs485.hpp>:
/// USART1, DMA1 channels 2 (RX) and 3 (TX), the driver-enable pin from PuppyConfig.hpp.
/// The board calls modbus::puppy_rs485::usart_isr() from its USART1 vector handler.
namespace hal {

/// BSOD when the USART cannot be set up
void init_rs485();

} // namespace hal

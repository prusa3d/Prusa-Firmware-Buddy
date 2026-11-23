/// @file
#pragma once

#include <cstddef>
#include <cstdint>
#include <device/hal.h>
#include <optional>
#include <puppy_shared/gpio_pin.hpp>
#include <utils/byte_utils.hpp>

/// Half-duplex RS485 link of a puppy to xlBuddy (Modbus RTU, the puppy answers requests),
/// shared by the STM32G0/C0 puppies. Register-level code on USART1, receiving on DMA1
/// channel 2 and transmitting on DMA1 channel 3; the board supplies <device/hal.h>.
///
/// Reception runs on DMA into one of two buffers. The USART receiver timeout ends a frame
/// after receiver_timeout_bits of silence. The USART interrupt then looks at the first byte
/// and drops a frame for another address, or one longer than max_frame_size, right there,
/// so the receiver keeps listening whatever the tasks do. A frame for our address is handed
/// to the task and the other buffer takes over. The first byte check only keeps foreign
/// frames out of the buffers; the Modbus layer still checks the address. Transmission runs
/// on DMA from the caller's buffer; the transmit-complete interrupt re-arms the receiver.
///
/// The board provides the clocks, the pins, the USART setup (UE, TE and RE on, DE either
/// driven by the USART or by a GPIO) and calls usart_isr() from its vector handler. No DMA
/// interrupt is used.
///
/// Thread contract: init() runs once before the Modbus task starts; all other calls except
/// usart_isr() belong to the Modbus task.
namespace modbus::puppy_rs485 {

inline constexpr uint32_t baud_rate = 230'400;
/// Modbus RTU frame limit
inline constexpr size_t max_frame_size = 256;

/// Silence that ends a frame, in bit times. Above the 1.5 characters Modbus allows inside a
/// frame, below the 3.5 characters the master keeps between frames, so the end is seen
/// before the next frame can start.
inline constexpr uint16_t receiver_timeout_bits = 33;

/// Driver-enable assertion time for a board whose USART drives DE, in 1/16 bit times: the
/// longest the USART allows, about 2 bits, so the transceiver switches on before the first
/// start bit.
inline constexpr uint32_t de_assertion_time = USART_CR1_DEAT_Msk >> USART_CR1_DEAT_Pos;

struct Config {
    /// Driver-enable pin toggled by software; nullopt when the USART drives DE itself.
    /// With a GPIO, each answer starts with an idle character, which gives the transceiver
    /// one character time to switch on before the first start bit.
    std::optional<hal::GPIOPin> de = std::nullopt;
    uint8_t address; ///< Our Modbus address; frames with another first byte never reach the task
};

/// Called once after the board set up the USART; the receiver stays off until the first
/// receive()
void init(const Config &config);

/// Waits up to @p timeout_ms for the next frame addressed to us; empty on timeout.
/// The first call turns the receiver on; from then on the interrupt hands frames over even
/// while the task is busy.
/// The frame is writable and 2-byte aligned (the Modbus layer rewrites a write request in
/// place) and stays valid until the next receive() or transmit() call.
[[nodiscard]] WritableBytes receive(uint32_t timeout_ms);

/// Answers the request returned by the last receive(): sends @p frame from the caller's
/// buffer and returns when the last byte is out and the receiver listens again. False, with
/// nothing sent, when the next frame on the bus is already arriving: the answer would
/// collide with it.
[[nodiscard]] bool transmit(Bytes frame);

/// Entry point for the board's USART interrupt vector. It must run within about 12 bit times
/// (52 us) of the frame end: later, the first byte of the next frame lands in the old frame
/// and both are lost.
void usart_isr();

} // namespace modbus::puppy_rs485

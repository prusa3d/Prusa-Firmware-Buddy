#pragma once

#include <cstdint>
#include <utils/byte_utils.hpp>

namespace hal {

/// Default ISR priority, used by ISRs that don't need a specific one
static constexpr uint8_t ISR_PRIORITY_DEFAULT = 2;

void init();

[[noreturn]] void panic();
[[noreturn]] void reset();

/// Half-duplex RS485 link to xlBuddy (puppy bus), driven from the Modbus task
namespace rs485 {
    void init();

    /// Transmit @p tx_data (if not empty), then block until a complete frame
    /// (terminated by line idle) has been received and return it.
    WritableBytes maybe_transmit_and_then_receive(WritableBytes tx_data);
} // namespace rs485

} // namespace hal

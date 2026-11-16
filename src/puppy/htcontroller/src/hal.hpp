#pragma once

#include <cstdint>
#include <stm32g0xx_hal.h>
#include <utils/byte_utils.hpp>

namespace hal {

/// Default ISR priority, used by ISRs that don't need a specific one
static constexpr uint8_t ISR_PRIORITY_DEFAULT = 2;

void init();

[[noreturn]] void panic();
[[noreturn]] void reset();

/// Resets after 10 ms, so that the log line written before gets out. The HAL tick runs from TIM7, so this works with
/// and without the scheduler.
[[noreturn]] void reset_after_log();

/// Dies on a failed HAL call: peripheral setup has no sensible recovery, and at runtime the reset takes the heater
/// off and leaves the peripheral in a known state.
void check(HAL_StatusTypeDef status);

/// Half-duplex RS485 link to xlBuddy (puppy bus), driven from the Modbus task
namespace rs485 {
    void init();

    /// Transmit @p tx_data (if not empty), then wait for a complete frame
    /// (terminated by line idle) and return it. Returns an empty span when no
    /// frame arrived within rs485_receive_timeout_ms; the receiver stays armed,
    /// so the caller simply calls again with nothing to transmit.
    WritableBytes maybe_transmit_and_then_receive(WritableBytes tx_data);
} // namespace rs485

} // namespace hal

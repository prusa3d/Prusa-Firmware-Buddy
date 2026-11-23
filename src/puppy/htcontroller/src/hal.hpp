#pragma once

#include <cstdint>
#include <stm32g0xx_hal.h>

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

/// Half-duplex RS485 link to xlBuddy (puppy bus); the shared driver in <modbus/puppy_rs485.hpp> serves it
void init_rs485();

} // namespace hal

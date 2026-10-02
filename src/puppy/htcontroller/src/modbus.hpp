#pragma once

#include <cstdint>

namespace htcontroller::modbus_task {

/// Modbus RTU server loop on the puppy bus. Never returns.
[[noreturn]] void run();

/// Time of the last request addressed to this board, the task start before
/// the first one. Used to detect that xlBuddy stopped talking to us.
uint32_t last_request_ms();

} // namespace htcontroller::modbus_task

#pragma once

#include <cstdint>
#include <htcontroller/modbus.hpp>
#include <optional>

namespace htcontroller::modbus_task {

/// Modbus RTU server loop on the puppy bus. Never returns.
[[noreturn]] void run();

/// Time of the last request addressed to this board, the task start before
/// the first one. Used to detect that xlBuddy stopped talking to us.
uint32_t last_request_ms();

/// Bus activity since the task started, for the alive log line.
struct Stats {
    uint32_t frames_received; ///< frames closed by a line idle, whatever their address or CRC
    uint32_t responses_sent; ///< valid requests for this board, each one answered
};
[[nodiscard]] Stats stats();

/// Last Control register file xlBuddy wrote, or nullopt before the first
/// one. This is the input of the heater control; a command whose activity
/// stops changing means xlBuddy is gone and the heater must not keep running
/// on it.
[[nodiscard]] std::optional<::htcontroller::modbus::Control> last_control();

} // namespace htcontroller::modbus_task

/// @file
#pragma once

#include <cstdint>

/// This file defines MODBUS register files, to be shared between client and server.
/// Resist the temptation to make this type-safe in any way! This is only used for
/// memory layout and should consist of 16-bit values, arrays and structures of such.
/// To ensure proper synchronization, you must always read/write entire register files.

namespace htcontroller::modbus {

/// MODBUS register file for reporting current status of the HT controller to xlBuddy.
struct Status {
    static constexpr uint16_t address = 0x8000;

    uint16_t node_state; ///< see node_state_* constants
    uint16_t uptime_s; ///< seconds since the application started, wraps
    uint16_t fault_flags; ///< bitfield of fault flags, 0 when healthy
};

// Values for Status::node_state
static constexpr uint16_t node_state_initializing = 0;
static constexpr uint16_t node_state_operational = 1;

} // namespace htcontroller::modbus

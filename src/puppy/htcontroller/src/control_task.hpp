/// @file
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <htcontroller/modbus.hpp>
#include <optional>

namespace htcontroller::control_task {

/// The heating loop. Never returns.
[[noreturn]] void run();

/// What the Modbus Status file reports, published at the end of every control window.
struct Snapshot {
    static constexpr size_t temperature_count = 3;

    /// chamber as read, then the heater outlet air (lower reading) and ribs (higher reading). nullopt without a valid
    /// reading.
    std::array<std::optional<int32_t>, temperature_count> temps_milli_c;
    /// chamber temperature the regulator holds: the chamber thermistor plus its share of the bed's rise over it;
    /// nullopt while the chamber thermistor has no reading
    std::optional<int32_t> chamber_milli_c;
    uint16_t applied_permille; ///< heater duty actually driven
    std::array<uint16_t, modbus::fan_count> fan_permille; ///< fan duties actually driven
    std::array<uint16_t, modbus::fan_count> fan_rpm; ///< fan speeds measured
    uint32_t duty_sum_permille; ///< sum of the applied duty over the windows since the last take_snapshot()
    uint32_t duty_windows; ///< number of those windows
    bool operational; ///< at least one control window has closed
    uint16_t fault_flags; ///< htcontroller::modbus::fault_* bits
    int32_t heater_peak_ma; ///< highest heater current since the last take_snapshot()
    int64_t heater_ma_sum; ///< sum of the heater current over the windows since the last take_snapshot()
};

/// Copies the snapshot and restarts the accumulations: average duty, average and peak current.
[[nodiscard]] Snapshot take_snapshot();

} // namespace htcontroller::control_task

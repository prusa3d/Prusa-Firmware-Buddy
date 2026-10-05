/// @file
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace htcontroller::control_task {

/// The heating loop. Never returns.
[[noreturn]] void run();

/// What the Modbus Status file reports, published at the end of every control window.
struct Snapshot {
    static constexpr size_t temperature_count = 3;

    /// chamber air, heater outlet air, heater ribs; nullopt without a valid reading
    std::array<std::optional<int32_t>, temperature_count> temps_milli_c;
    uint16_t applied_permille; ///< heater duty actually driven
    uint32_t duty_sum_permille; ///< sum of the applied duty over the windows since the last take_snapshot()
    uint32_t duty_windows; ///< number of those windows
    bool operational; ///< at least one control window has closed
};

/// Copies the snapshot and restarts the average-duty accumulation.
[[nodiscard]] Snapshot take_snapshot();

} // namespace htcontroller::control_task

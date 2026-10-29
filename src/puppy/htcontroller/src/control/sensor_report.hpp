/// @file
#pragma once

#include <cstdint>

/// Turns the per-window sensor state into the one the master is told about. The control task cuts the heater on
/// every bad window at once. This class only decides what the status register says. The fault is reported once it
/// has lasted raise_ms without a break, and stays reported until the last bad window is hold_ms old: one report per
/// episode. A drop-out shorter than raise_ms with nothing reported yet is not reported at all.
///
/// HAL-free, one call per control window.
class SensorReport final {
public:
    struct Config {
        uint32_t raise_ms; ///< the fault must last this long before it is reported
        uint32_t hold_ms; ///< reported for at least this long after the last bad window
    };

    /// Keeps a reference to the config, which must outlive the report.
    constexpr explicit SensorReport(const Config &config)
        : config_(config) {}

    /// Once per control window. True while the fault is reported to the master.
    [[nodiscard]] bool update(bool sensor_bad, uint32_t now_ms);

    [[nodiscard]] const Config &config() const { return config_; }

private:
    const Config &config_;
    bool bad_ { false }; ///< the previous window was bad
    uint32_t bad_since_ms_ { 0 }; ///< the first window of the current run of bad windows
    uint32_t bad_last_ms_ { 0 }; ///< the last bad window
    bool reported_ { false };
};

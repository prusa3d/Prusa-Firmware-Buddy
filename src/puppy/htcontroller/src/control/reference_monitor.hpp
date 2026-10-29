/// @file
#pragma once

#include <cstdint>

/// Checks that the ADC can be trusted: VDDA, measured against VREFINT, is in the plausible window of the 3V3 rail,
/// and the scan was not restarted after an overrun lately. A VDDA outside the window means the measuring chain is at
/// fault. A restart means the DMA was held off the bus, and the readings count as suspect for the hold time after it.
/// The caller holds the heater off while this reports. Nothing latches.
///
/// HAL-free, one call per control window.
class ReferenceMonitor final {
public:
    struct Config {
        uint32_t vdda_min_mv;
        uint32_t vdda_max_mv;
        uint32_t restart_hold_ms; ///< how long after a scan restart the readings count as suspect
    };

    struct Input {
        uint32_t now_ms;
        uint32_t vdda_mv;
        uint32_t scan_restarts; ///< the running count of scan restarts. Only its changes matter.
    };

    /// Keeps a reference to the config, which must outlive the monitor.
    constexpr explicit ReferenceMonitor(const Config &config)
        : config_(config) {}

    /// Once per control window. True while VDDA is out of range or a scan restart is recent.
    [[nodiscard]] bool update(const Input &in);

    [[nodiscard]] const Config &config() const { return config_; }

private:
    const Config &config_;
    uint32_t restarts_ { 0 };
    uint32_t restart_ms_ { 0 };
    bool restarted_ { false };
};

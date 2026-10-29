#pragma once

#include <utils/timing/latching_debouncer.hpp>

#include <cstdint>

/// Checks that a commanded fan turns, on the MEASURED rpm. The fan is judged after it was powered and commanded
/// above self start for the spin-up time. It is reported when its speed stays under the floor for the hold time.
/// The caller latches the report.
class FanMonitor final {
public:
    struct Config {
        uint16_t self_start_permille; ///< below this the fan is not expected to turn
        uint32_t min_rpm; ///< the floor of a turning fan
        uint32_t spinup_ms; ///< grace from power and command to a readable speed
        uint32_t hold_ms;
    };

    struct Input {
        uint32_t now_ms;
        uint16_t duty;
        uint32_t rpm;
        bool powered; ///< the 24 V rail is up and settled; nothing turns otherwise, whatever the duty
    };

    /// Keeps a reference to the config, which must outlive the monitor.
    explicit constexpr FanMonitor(const Config &config)
        : config_(config) {}

    /// Once per control window. True while the fan has been expected to turn and does not.
    [[nodiscard]] bool update(const Input &in);

    [[nodiscard]] const Config &config() const { return config_; }

private:
    const Config &config_;
    utils::LatchingDebouncer expected_; // commanded above self start and powered, for the spin-up time
    utils::LatchingDebouncer stalled_;
};

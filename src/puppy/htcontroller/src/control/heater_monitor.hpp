#pragma once

#include <cstdint>

/// Checks that the heater follows the duty: current flows while the duty runs, none flows at duty 0, and the
/// element sensors warm up while it is powered. Each condition must hold for its time. The caller latches a stuck
/// heater and no rise; no load clears by itself after retry_ms.
class HeaterMonitor final {
public:
    struct Config {
        uint16_t no_load_min_duty_permille; ///< below this the expected power is too close to load_present_mw to judge
        int32_t load_present_mw;
        uint32_t no_load_hold_ms;
        int32_t stuck_rail_ma; ///< rail current at duty 0 that the fans alone cannot draw
        uint32_t stuck_hold_ms;
        int32_t no_rise_min_power_mw; ///< the no-rise check is judged only at this much power
        int32_t no_rise_min_milli_k; ///< the ribs must read this much above the chamber air
        uint32_t no_rise_hold_ms;
        uint32_t retry_ms; ///< no load stays reported this long after its last detection
    };

    struct Input {
        uint32_t now_ms;
        uint16_t duty_ran; ///< the duty that ran while the window was measured
        int32_t power_mw; ///< heater power from the baseline-corrected current
        int32_t rail_ma; ///< everything past the shunt, fans included, uncorrected
        bool have_measurement; ///< the current baseline has been captured
        bool rail_enabled; ///< the firmware holds the rail enable up; nothing can draw otherwise
        bool hw_latch_active; ///< the hardware latch holds the rail down, so no load is expected
        bool ribs_valid;
        int32_t ribs_milli_c; ///< the higher heater sensor
        bool chamber_valid;
        int32_t chamber_milli_c; ///< the chamber thermistor as read, not the corrected value
    };

    struct Faults {
        bool no_load; ///< the duty ran and nothing drew power, held for retry_ms
        bool heater_stuck; ///< current flows at duty 0
        bool no_rise; ///< the heater is powered and its sensors do not read above the chamber air
    };

    /// Keeps a reference to the config, which must outlive the monitor.
    explicit constexpr HeaterMonitor(const Config &config)
        : config_(config) {}

    /// Once per control window, after that window's current measurement.
    [[nodiscard]] Faults update(const Input &in);

private:
    // True once the condition has held for hold_ms; any update without the condition starts over.
    class HoldTimer {
    public:
        bool update(bool condition, uint32_t now_ms, uint32_t hold_ms);

    private:
        bool seen_ { false };
        uint32_t seen_ms_ { 0 };
    };

    /// True from a detection until retry_ms after the last one. The held heater cannot be judged, so the detection
    /// stops and the heater gets another try.
    class RetryHold final {
    public:
        [[nodiscard]] bool update(bool detected, uint32_t now_ms, uint32_t retry_ms) {
            if (detected) {
                held_ = true;
                detected_ms_ = now_ms;
            } else if (held_ && static_cast<uint32_t>(now_ms - detected_ms_) >= retry_ms) {
                held_ = false;
            }
            return held_;
        }

    private:
        bool held_ { false };
        uint32_t detected_ms_ { 0 };
    };

    const Config &config_;
    HoldTimer no_load_;
    HoldTimer stuck_;
    HoldTimer no_rise_;
    RetryHold no_load_retry_;
};

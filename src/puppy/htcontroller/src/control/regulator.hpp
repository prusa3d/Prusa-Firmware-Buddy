#pragma once

#include "permille.hpp"
#include "thermistor.hpp"

#include <cstdint>

/// Fixed-setpoint chamber regulator on one thermistor: a plain proportional band. Full power at or below the
/// setpoint, falling linearly to zero at setpoint + band.
///
/// Samples arrive every control window (50 ms) and are averaged over one regulation period (5 s); the output is solved
/// once per period on that mean. It is a FRACTION of full power, in per-mille: the controller multiplies it by the
/// limiter's ceiling every window, and the ceiling is the duty that delivers the budget. So 500 means half the budget
/// whatever the element's resistance, and the band is linear in watts. The limiter still sits underneath as a MIN --
/// the element draws 20 A cold against a 15 A hardware latch and nothing here is allowed to bypass that.
///
/// P only: a band has no memory, so there is nothing to wind up, and zero heater power at setpoint + band is
/// guaranteed whatever the room or the bed. Where it settles inside the band depends on how much power holding takes:
/// at the setpoint when that is the whole budget (a cold room, no bed), towards the top when it is next to nothing
/// (a 38 C room with the bed on, which alone holds ~60 C).
///
/// What it does NOT stop is heat already delivered: the heater feeds the lower space and the chamber sensor sees it
/// later, so with a long enough lag the chamber still runs past the top of the band after the heater is off.
///
/// HAL-free on purpose, so it can be driven against a chamber model on a host.
class Regulator final {
public:
    struct Config {
        int32_t setpoint_milli_c; ///< full power at or below, e.g. 60000 -- the value from reset
        int32_t setpoint_max_milli_c; ///< set_setpoint_milli_c() clamps to this
        uint32_t band_milli_k; ///< power falls to zero this far above the setpoint; 0 = on/off at the setpoint
        uint32_t period_ms; ///< e.g. 5000
    };

    constexpr Regulator(const Thermistor &sensor, const Config &config)
        : sensor_(&sensor)
        , config_(config)
        , setpoint_milli_c_(config.setpoint_milli_c)
        , band_milli_k_(config.band_milli_k) {}

    /// Clears every state variable, enables, and schedules the first tick one period from now.
    void start(uint32_t now_ms);
    /// Disables and zeroes the output.
    void stop();
    [[nodiscard]] bool enabled() const { return enabled_; }
    [[nodiscard]] const Config &config() const { return config_; }

    /// Where the band sits, live. Starts at the config's values and lasts until reset: the master moves it without a
    /// reflash, and the next period solves against the new values.
    [[nodiscard]] int32_t setpoint_milli_c() const { return setpoint_milli_c_; }
    [[nodiscard]] uint32_t band_milli_k() const { return band_milli_k_; }
    void set_setpoint_milli_c(int32_t milli_c);
    void set_band_milli_k(uint32_t milli_k) { band_milli_k_ = milli_k; }

    /// Once per control window. Reads the sensor; a sensor without a temperature is skipped, not counted.
    void sample();
    /// The same with the reading supplied, for driving the regulator without a sensor.
    void sample(int32_t milli_c);

    /// Once per control window. Returns true when a period closed and output() holds a new value.
    bool update(uint32_t now_ms);

    /// Per-mille of full power: 1000 at or below the setpoint, 0 at or above setpoint + band.
    [[nodiscard]] uint16_t output() const { return output_; }
    [[nodiscard]] bool average_valid() const { return avg_valid_; }
    [[nodiscard]] int32_t average_milli_c() const { return avg_milli_c_; }

private:
    const Thermistor *sensor_;
    Config config_;
    int32_t setpoint_milli_c_;
    uint32_t band_milli_k_;

    bool enabled_ { false };
    uint32_t next_ms_ { 0 };
    int32_t sum_milli_c_ { 0 }; // <= 100 samples x 130000 mC, fits
    uint16_t count_ { 0 };
    int32_t avg_milli_c_ { 0 };
    bool avg_valid_ { false };
    uint16_t output_ { 0 };
};

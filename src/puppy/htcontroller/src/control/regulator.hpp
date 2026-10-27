#pragma once

#include <cstdint>

/// Fixed-setpoint chamber regulator on the chamber temperature it is fed: a proportional band with an optional
/// integral term. Full power at or below the setpoint, falling linearly to zero at setpoint + band; with an integral
/// the band's bias is worked off so the chamber holds AT the setpoint instead of 1-3 K inside the band.
///
/// Samples arrive every control window (50 ms) and are averaged over one regulation period (5 s); the output is solved
/// once per period on that mean. It is a FRACTION of full power, in per-mille: the controller multiplies it by the
/// limiter's ceiling every window, and the ceiling is the duty that delivers the budget. So 500 means half the budget
/// whatever the element's resistance, and the band is linear in watts. The limiter still sits underneath as a MIN --
/// the element draws 20 A cold against a 15 A hardware latch and nothing here is allowed to bypass that.
///
/// With ti_ms == 0 this is a pure proportional band: a band has no memory, so there is nothing to wind up, and zero
/// heater power at setpoint + band is guaranteed whatever the room or the bed. Where it settles inside the band
/// depends on how much power holding takes: at the setpoint when that is the whole budget (a cold room, no bed),
/// towards the top when it is next to nothing (a 38 C room with the bed on, which alone holds ~60 C).
///
/// With ti_ms > 0 an integrator (series form, Kp * e * T / Ti) removes that offset. It is kept in ppm of full power so
/// a 0.1 K error does not round to zero, integrates only while the unclamped demand is inside (0, 1000) per-mille so
/// it cannot wind up against a saturated output, and is clamped to [-1000, 0] per-mille: it can only take the band's
/// positive bias away, never add power above the band, so warm-up and the zero-power ceiling are unchanged. Reset on
/// start, stop and while a cut-off holds the heater.
///
/// Two of these can share the heater as a selector pair: each regulates its own temperature and the heater runs at
/// the SMALLER output. The one not selected must not integrate against power that is not being delivered: it TRACKS
/// instead, its integral set so that its output equals the power the other one delivers. Each then takes over the
/// moment its own temperature passes its setpoint, from the operating power rather than from full power some kelvin
/// later -- and neither can drift: a limiter that merely held or forgot its bias while unselected would let its
/// temperature ride up through the band at any demand below full power.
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
        uint32_t ti_ms; ///< integral time; 0 = pure proportional band
    };

    /// The integrator's unit and range: ppm of full power, and only ever a reduction of the band's bias.
    static constexpr int32_t full_power_ppm = 1'000'000;
    static constexpr int32_t integral_min = -full_power_ppm;
    static constexpr int32_t integral_max = 0;

    constexpr explicit Regulator(const Config &config)
        : config_(config)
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

    /// Once per control window, with the chamber temperature. A window whose thermistor has no reading is
    /// skipped by not calling this, so it is not counted.
    void sample(int32_t milli_c);

    /// Once per control window. Returns true when a period closed and output() holds a new value.
    bool update(uint32_t now_ms);

    /// Per-mille of full power: 0 at or above setpoint + band, otherwise the band's demand less what the integrator
    /// has worked off.
    [[nodiscard]] uint16_t output() const { return output_; }
    [[nodiscard]] bool average_valid() const { return avg_valid_; }
    [[nodiscard]] int32_t average_milli_c() const { return avg_milli_c_; }

    /// The integrator, in ppm of full power. A cut-off that holds the heater resets it, except a short sensor
    /// drop-out: integrating against a heater that is not running would be windup by another name.
    [[nodiscard]] int32_t integral_ppm() const { return integral_ppm_; }
    void reset_integral() { integral_ppm_ = 0; }
    /// Preloads the integrator to integral_min. The output is then zero until the temperature has dropped below the
    /// setpoint and only then climbs over Ti: a restart from nothing.
    void preload_integral_min() { integral_ppm_ = integral_min; }
    /// Sets the integrator so that output() equals the given value, within the integrator's range: the anti-windup
    /// of a regulator whose output is not the one the heater runs at. Call after update() on a tick; does nothing
    /// without a valid average or in the pure proportional band.
    void track(uint16_t output);

private:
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
    int32_t integral_ppm_ { 0 };
    int64_t p_ppm_ { 0 }; // the proportional term of the last tick, unclamped
};

#pragma once

#include <cstdint>
#include <optional>
#include <variant>

struct NtcConfig {
    float r25_ohm;
    float beta_k;
    float pullup_ohm; ///< the divider's pull-up; differs per channel

    bool operator==(const NtcConfig &) const = default;
};

/// NTC to ground, pull-up to 3V3, read at the divider node:
///     R = pullup * raw / (full_scale - raw)
/// then the beta model. Validated against Marlin table 2004 on ELDEV-584: at 20 C it gives 128.5 kOhm, which the
/// table lists exactly.
///
/// Reads a channel mean the ADC scanner keeps updating, so update() is arithmetic only -- it never touches the ADC.
///
/// Float on purpose: the M0+ has no FPU, and one conversion is ~5000 soft-float instructions (~100 us at 64 MHz,
/// emulated), three per 50 ms window -- under 1 % of the core, for ~4.6 kB of libm and libgcc in flash.
class Thermistor final {
public:
    static constexpr float zero_celsius_kelvin = 273.15f;

    struct NoData {};
    struct Open {}; ///< node at 3V3 -- nothing connected, or a broken wire
    struct Shorted {}; ///< node at ground -- shorted sensor or wiring
    struct Measurement {
        uint32_t ohms;
        int32_t milli_c;
    };
    /// A temperature exists only while the sensor is off both rails; the alternatives keep a consumer from reading
    /// one that is not there.
    using Reading = std::variant<NoData, Open, Shorted, Measurement>;

    constexpr Thermistor(const char *name, const uint16_t *raw_source, const NtcConfig &config)
        : name_(name)
        , raw_source_(raw_source)
        , config_(config) {}

    /// Once per control window: converts the current channel mean, or flags a sensor sitting at either rail.
    void update();

    [[nodiscard]] const Reading &reading() const { return reading_; }
    /// The temperature of a Measurement, nothing otherwise.
    [[nodiscard]] std::optional<int32_t> milli_celsius() const;
    [[nodiscard]] uint16_t raw() const { return raw_; }

    [[nodiscard]] const char *name() const { return name_; }
    /// What this object was built with, for the binding check of the control loop
    [[nodiscard]] const uint16_t *source() const { return raw_source_; }
    [[nodiscard]] const NtcConfig &config() const { return config_; }

private:
    const char *name_;
    const uint16_t *raw_source_;
    NtcConfig config_;
    uint16_t raw_ { 0 };
    Reading reading_ { NoData {} };
};

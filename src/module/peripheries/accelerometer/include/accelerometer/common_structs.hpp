#pragma once

#include <cstdint>

namespace accelerometer {
struct Acceleration;
struct RawAcceleration;

struct Acceleration {
    Acceleration() = default;
    Acceleration(float val1, float val2, float val3);
    Acceleration(const RawAcceleration &raw);
    float val[3];
};

struct RawAcceleration {
    Acceleration to_acceleration() const;
    int16_t val[3];
};

/// Full scale every accelerometer is set to, in g.
/// M958 excites resonances that exceed ±2 g, so ±2 g would clip them.
inline constexpr float full_scale_g = 4.f;

constexpr float raw_to_accel(const int16_t &raw) {
    static constexpr float standard_gravity = 9.80665f;
    static constexpr int16_t max_value = 0b0111'1111'1111'1111;
    static constexpr float factor = full_scale_g * standard_gravity / max_value;
    return raw * factor;
}

enum class Error {
    none,
    communication,
    no_active_tool,
    busy,
    overflow_sensor, ///< Data not consistent, sample overrun on accelerometer sensor
    overflow_buddy, ///< Data not consistent, sample missed on buddy
    overflow_dwarf, ///< Data not consistent, sample missed on dwarf
    overflow_possible, ///< Data not consistent, sample possibly lost in transfer

    _cnt
};
} // namespace accelerometer

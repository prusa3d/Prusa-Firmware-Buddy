/// @file
#pragma once

#include "dimming_mode.hpp"

#include <utils/uncopyable.hpp>

#include <atomic>

namespace buddy {

/// Dims the lights down when the printer is idle.
/// Every light that dims asks this, so they all dim at the same moment.
/// Safe to call from any thread.
class LightDimmer final : public Uncopyable {
public:
    static LightDimmer &instance();

    DimmingMode get_mode() const;
    void set_mode(DimmingMode value);

    /// Brightness the lights dim down to, 0 = off, 255 = full
    uint8_t get_dimmed_brightness() const;
    void set_dimmed_brightness(uint8_t value);

    /// Call periodically, before the lights read the dimming state.
    void update();

    /// True while the lights are dimmed down.
    /// Honours the mode, the activity of the user and the printing state.
    bool is_dimmed() const;

private:
    LightDimmer();

    // Cached from the config store, whose getter takes a mutex
    std::atomic<DimmingMode> mode_;
    std::atomic<uint8_t> dimmed_brightness_;

    std::atomic<bool> is_dimmed_ = false;
};

} // namespace buddy

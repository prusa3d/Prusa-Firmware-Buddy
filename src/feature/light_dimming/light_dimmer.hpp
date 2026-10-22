/// @file
#pragma once

#include "dimming_mode.hpp"

#include <utils/uncopyable.hpp>

#include <atomic>
#include <cstdint>

namespace buddy {

/// Whether a light dims down also while an alert (warning, error, power panic) is shown.
/// Lights that show the printer state keep alerts bright, so a problem remains visible when nobody is around.
enum class DimDuringAlerts : bool {
    no,
    yes,
};

/// Dims the lights down when the printer is idle.
/// Every light that dims asks this, so they all dim at the same moment.
/// Safe to call from any thread.
class LightDimmer final : public Uncopyable {
public:
    static constexpr uint32_t dim_down_ms = 5000; ///< Duration of the transition to dimmed
    static constexpr uint32_t dim_up_ms = 500; ///< Duration of the transition back to bright

    static LightDimmer &instance();

    [[nodiscard]] DimmingMode get_mode() const;
    void set_mode(DimmingMode value);

    /// Brightness the lights dim down to, 0 = off, 255 = full
    [[nodiscard]] uint8_t get_dimmed_brightness() const;
    void set_dimmed_brightness(uint8_t value);

    /// Call periodically, before the lights read the dimming state.
    void update();

    /// True while the light is dimmed down.
    /// Honours the mode, the activity of the user, the printing state and the alerts.
    [[nodiscard]] bool is_dimmed(DimDuringAlerts dim_during_alerts) const;

    /// How far the light got with dimming down, 0 = bright, 1 = dimmed.
    /// Follows is_dimmed() over dim_down_ms or dim_up_ms, for lights that do not run their own transitions.
    float dim_factor(DimDuringAlerts dim_during_alerts) const;

private:
    LightDimmer();

    // Cached from the config store, whose getter takes a mutex
    std::atomic<DimmingMode> mode_;
    std::atomic<uint8_t> dimmed_brightness_;

    std::atomic<bool> is_dimmed_ = false; ///< Dimmed regardless of alerts
    std::atomic<bool> is_alert_ = false;
    std::atomic<float> dim_factor_ = 0; ///< Regardless of alerts

    uint32_t last_update_ms_ = 0; ///< Only touched by update()
};

} // namespace buddy

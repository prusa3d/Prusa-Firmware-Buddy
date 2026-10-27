/// @file
#include "light_dimmer.hpp"

#include <feature/activity_tracker/activity_tracker.hpp>
#include <config_store/store_instance.hpp>
#include <leds/status_leds_handler.hpp>
#include <marlin_server.hpp>
#include <timing.h>

#include <algorithm>
#include <cmath>

namespace buddy {

namespace {

    /// Whether the mode lets the lights dim down right now
    bool mode_allows_dimming(DimmingMode mode) {
        switch (mode) {
        case DimmingMode::never:
            return false;
        case DimmingMode::always:
            return true;
        case DimmingMode::not_printing:
            return !marlin_server::is_printing();
        case DimmingMode::_cnt:
            break;
        }
        return false;
    }

    constexpr bool is_alert(leds::StateAnimation state) {
        return state == leds::StateAnimation::Warning
            || state == leds::StateAnimation::Error
            || state == leds::StateAnimation::PowerPanic;
    }

} // namespace

LightDimmer &LightDimmer::instance() {
    static LightDimmer instance;
    return instance;
}

LightDimmer::LightDimmer()
    : mode_(config_store().lights_dimming_mode.get())
    , dimmed_brightness_(config_store().lights_dimmed_brightness.get()) {
}

DimmingMode LightDimmer::get_mode() const {
    return mode_;
}

void LightDimmer::set_mode(DimmingMode value) {
    config_store().lights_dimming_mode.set(value);
    mode_ = value;
}

uint8_t LightDimmer::get_dimmed_brightness() const {
    return dimmed_brightness_;
}

void LightDimmer::set_dimmed_brightness(uint8_t value) {
    config_store().lights_dimmed_brightness.set(value);
    dimmed_brightness_ = value;
}

void LightDimmer::update() {
    is_alert_ = is_alert(leds::StatusLedsHandler::instance().current_animation());

    const bool dimmed = mode_allows_dimming(mode_) && ActivityTracker::instance().is_idle();
    const uint32_t now_ms = ticks_ms();
    const float transition_ms = dimmed ? dim_down_ms : -static_cast<float>(dim_up_ms);
    dim_factor_ = std::clamp(dim_factor_ + static_cast<float>(now_ms - last_update_ms_) / transition_ms, 0.f, 1.f);
    last_update_ms_ = now_ms;
}

uint8_t LightDimmer::brightness(uint8_t max_brightness, DimDuringAlerts dim_during_alerts) const {
    const float dim_factor = dim_during_alerts == DimDuringAlerts::no && is_alert_ ? 0.f : dim_factor_.load();
    const float bright = max_brightness;
    const float dimmed = std::min(dimmed_brightness_.load(), max_brightness);
    return static_cast<uint8_t>(std::lround(std::lerp(bright, dimmed, dim_factor)));
}

} // namespace buddy

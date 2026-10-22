/// @file
#include "light_dimmer.hpp"

#include <feature/activity_tracker/activity_tracker.hpp>
#include <config_store/store_instance.hpp>
#include <leds/status_leds_handler.hpp>
#include <marlin_server.hpp>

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
    is_dimmed_ = mode_allows_dimming(mode_) && ActivityTracker::instance().is_idle();
    is_alert_ = is_alert(leds::StatusLedsHandler::instance().current_animation());
}

bool LightDimmer::is_dimmed(DimDuringAlerts dim_during_alerts) const {
    return is_dimmed_ && (dim_during_alerts == DimDuringAlerts::yes || !is_alert_);
}

} // namespace buddy

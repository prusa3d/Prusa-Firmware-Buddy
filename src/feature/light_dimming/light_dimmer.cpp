/// @file
#include "light_dimmer.hpp"

#include <feature/activity_tracker/activity_tracker.hpp>
#include <config_store/store_instance.hpp>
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

} // namespace

LightDimmer &LightDimmer::instance() {
    static LightDimmer instance;
    return instance;
}

LightDimmer::LightDimmer()
    : mode_(config_store().lights_dimming_mode.get()) {
}

DimmingMode LightDimmer::get_mode() const {
    return mode_;
}

void LightDimmer::set_mode(DimmingMode value) {
    config_store().lights_dimming_mode.set(value);
    mode_ = value;
}

void LightDimmer::update() {
    is_dimmed_ = mode_allows_dimming(mode_) && ActivityTracker::instance().is_idle();
}

bool LightDimmer::is_dimmed() const {
    return is_dimmed_;
}

} // namespace buddy

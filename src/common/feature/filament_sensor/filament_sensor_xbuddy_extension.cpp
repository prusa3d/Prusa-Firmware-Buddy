#include "filament_sensor_xbuddy_extension.hpp"

#include <cinttypes>

#include <feature/xbuddy_extension/xbuddy_extension.hpp>
#include "metric.h"

METRIC_DEF(metric_side, "side_fsensor", METRIC_VALUE_CUSTOM, 49, METRIC_DISABLED);

void FSensorXBuddyExtension::cycle() {
    state = interpret_state();
}

void FSensorXBuddyExtension::record_state() {
    metric_record_custom(&metric_side, ",n=%u st=%ui", id_.index, static_cast<unsigned>(get_state()));
}

int32_t FSensorXBuddyExtension::GetFilteredValue() const {
    return buddy::xbuddy_extension().filament_sensor().transform([](auto v) { return static_cast<int>(v); }).value_or(-1);
}

FilamentSensorState FSensorXBuddyExtension::interpret_state() const {
    switch (buddy::xbuddy_extension().status()) {

    case buddy::XBuddyExtension::Status::disabled:
        return FilamentSensorState::Disabled;

    case buddy::XBuddyExtension::Status::not_connected:
        return FilamentSensorState::NotConnected;

    case buddy::XBuddyExtension::Status::ready:
        // Continue
        break;
    }

    switch (buddy::xbuddy_extension().filament_sensor().value_or(buddy::XBuddyExtension::FilamentSensorState::uninitialized)) {

    case buddy::XBuddyExtension::FilamentSensorState::disconnected:
        return FilamentSensorState::NotConnected;

    case buddy::XBuddyExtension::FilamentSensorState::uninitialized:
        return FilamentSensorState::NotInitialized;

    case buddy::XBuddyExtension::FilamentSensorState::has_filament:
        return FilamentSensorState::HasFilament;

    case buddy::XBuddyExtension::FilamentSensorState::no_filament:
        return FilamentSensorState::NoFilament;
    }

    return FilamentSensorState::NotInitialized;
}

/// @file
#include "screen_menu_sensor_info.hpp"

#include <img_resources.hpp>
#include <common/sensor_data.hpp>
#include <option/has_indx.h>

#if HAS_HTCONTROLLER()
    #include <cmath>
    #include <puppies/htcontroller.hpp>
#endif

#if HAS_DWARF() || HAS_INDX()

MI_INFO_HEAD_PCB_TEMPERATURE::MI_INFO_HEAD_PCB_TEMPERATURE()
    : MenuItemAutoUpdatingLabel {
        _("Head PCB Temperature"),
        standard_print_format::temp_c,
        [](auto) { return SensorData::head_pcb_temperature(); },
    } {}

MI_INFO_HEAD_MCU_TEMPERATURE::MI_INFO_HEAD_MCU_TEMPERATURE()
    : MenuItemAutoUpdatingLabel {
        _("Head MCU Temperature"),
        standard_print_format::temp_c,
        [](auto) { return SensorData::head_mcu_temperature(); },
    } {}

#endif

#if HAS_INDX()

MI_INFO_HEAD_AMBIENT_TEMPERATURE::MI_INFO_HEAD_AMBIENT_TEMPERATURE()
    : MenuItemAutoUpdatingLabel {
        _("Head Ambient Temperature"),
        standard_print_format::temp_c,
        [](auto) { return SensorData::head_ambient_temperature(); },
    } {}

MI_INFO_NOZZLE_TEMP_UNCOMPENSATED::MI_INFO_NOZZLE_TEMP_UNCOMPENSATED()
    : MenuItemAutoUpdatingLabel {
        _("Nozzle Raw Temperature"),
        standard_print_format::temp_c,
        [](auto) { return SensorData::nozzle_temp_uncompensated(); },
    } {}

MI_INFO_NOZZLE_POWER::MI_INFO_NOZZLE_POWER()
    : MenuItemAutoUpdatingLabel {
        _("Nozzle Power"),
        "%.1f W",
        [](auto) { return sensor_data().nozzle_power_W(); },
    } {}

MI_INFO_RINGDOWN_DECAY::MI_INFO_RINGDOWN_DECAY()
    : MenuItemAutoUpdatingLabel {
        _("Ringdown Decay"),
        "%d",
        [](auto) { return SensorData::ringdown_decay(); },
    } {}

#endif

#if HAS_HTCONTROLLER()

namespace {
float ht_temperature(std::optional<float> buddy::puppies::HtController::Status::*field) {
    const auto status = buddy::puppies::htcontroller.get_status();
    return status ? (status.value().*field).value_or(NAN) : NAN;
}
} // namespace

MI_INFO_HT_CHAMBER_THERMISTOR::MI_INFO_HT_CHAMBER_THERMISTOR()
    : MenuItemAutoUpdatingLabel {
        _("Chamber Thermistor"),
        standard_print_format::temp_c,
        [](auto) { return ht_temperature(&buddy::puppies::HtController::Status::chamber_temp); },
    } {
    set_is_hidden(!buddy::puppies::htcontroller.is_enabled());
}

MI_INFO_HT_OUTLET_TEMPERATURE::MI_INFO_HT_OUTLET_TEMPERATURE()
    : MenuItemAutoUpdatingLabel {
        _("Heater Outlet Temp."),
        standard_print_format::temp_c,
        [](auto) { return ht_temperature(&buddy::puppies::HtController::Status::outlet_temp); },
    } {
    set_is_hidden(!buddy::puppies::htcontroller.is_enabled());
}

MI_INFO_HT_RIBS_TEMPERATURE::MI_INFO_HT_RIBS_TEMPERATURE()
    : MenuItemAutoUpdatingLabel {
        _("Heater Ribs Temp."),
        standard_print_format::temp_c,
        [](auto) { return ht_temperature(&buddy::puppies::HtController::Status::ribs_temp); },
    } {
    set_is_hidden(!buddy::puppies::htcontroller.is_enabled());
}

#endif

ScreenMenuSensorInfo::ScreenMenuSensorInfo()
    : ScreenMenuSensorInfo_ {
        _("SENSOR INFO"),
        &img::info_16x16,
    } {
    EnableLongHoldScreenAction();
    ClrMenuTimeoutClose();
}

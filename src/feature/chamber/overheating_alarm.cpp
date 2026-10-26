#include "overheating_alarm.hpp"

#include <marlin_server.hpp>
#include <module/temperature.h>

namespace buddy {

bool ChamberOverheatingAlarm::step(bool overheating, bool critical) {
    if (critical) {
        if (critical_warning_shown_ && !marlin_server::is_printing()) {
            return false;
        }
        marlin_server::print_abort();
        thermalManager.disable_all_heaters();
        marlin_server::set_warning(WarningType::ChamberCriticalTemperature);
        critical_warning_shown_ = true;
        return true;
    }

    if (overheating) {
        if (!overheating_warning_shown_ && !marlin_server::is_warning_active(WarningType::ChamberOverheatingTemperature)) {
            marlin_server::set_warning(WarningType::ChamberOverheatingTemperature);
            overheating_warning_shown_ = true;
        }
        return false;
    }

    overheating_warning_shown_ = false;
    critical_warning_shown_ = false;
    return false;
}

} // namespace buddy

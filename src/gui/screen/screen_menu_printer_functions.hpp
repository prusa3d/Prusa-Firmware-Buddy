/// @file
#pragma once

#include <basic_screen_menu.hpp>

#include <MItem_tools.hpp>
#include <MItem_menus.hpp>
#include <MItem_hardware.hpp>

#include <option/has_loadcell.h>
#include <option/has_indx.h>
#include <option/has_emergency_stop.h>
#include <option/has_auto_retract.h>

#include <option/has_crash_detection.h>
#if HAS_CRASH_DETECTION()
    #include <MItem_crash.hpp>
#endif

#include <option/has_modular_bed.h>
#if HAS_MODULAR_BED()
    #include <screen_menu_modular_bed.hpp>
#endif

#include <option/has_switchable_auto_retract.h>
#if HAS_SWITCHABLE_AUTO_RETRACT()
    #include <gui/menu_item/specific/menu_items_auto_retract.hpp>
#endif

using ScreenMenuPrinterFunctions_ = BasicScreenMenu<
    MI_STEALTH_MODE,

    // Filament related
    MI_FS_AUTOLOAD,
#if HAS_SWITCHABLE_AUTO_RETRACT()
    MI_AUTO_RETRACT_ENABLE,
#endif
#if HAS_AUTO_RETRACT()
    MI_PRE_NOZZLE_CLEANING_RETRACT,
#endif

// Bed related
#if HAS_MODULAR_BED()
    MI_HEAT_ENTIRE_BED,
#endif

// Stucksities, runouts, emergencies
#if HAS_LOADCELL() && !HAS_INDX()
    MI_STUCK_FILAMENT_DETECTION,
#endif
#if HAS_CRASH_DETECTION()
    MI_GCODE_INTERRUPTS,
#endif
#if HAS_EMERGENCY_STOP()
    MI_EMERGENCY_STOP_ENABLE,
#endif

    // Various checks
    MI_GCODE_CHECKS,
    MI_GCODE_VERIFY,
    MI_FAN_CHECK,

// Crash related
#if HAS_CRASH_DETECTION()
    MI_CRASH_DETECTION,
    MI_CRASH_SENSITIVITY_XY, MI_CRASH_MAX_PERIOD_X, MI_CRASH_MAX_PERIOD_Y,
    #if HAS_DRIVER(TMC2130)
    MI_CRASH_FILTERING,
    #endif
#endif

    MI_ALWAYS_HIDDEN>;

class ScreenMenuPrinterFunctions final : public ScreenMenuPrinterFunctions_ {
public:
    ScreenMenuPrinterFunctions()
        : ScreenMenuPrinterFunctions_ {
            _("PRINTER FUNCTIONS"),
            &img::settings_16x16,
        } {}
};

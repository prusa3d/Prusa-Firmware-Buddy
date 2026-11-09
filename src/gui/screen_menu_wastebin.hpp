/// @file
#pragma once

#include <screen_menu.hpp>
#include <WindowMenuItems.hpp>
#include <MItem_tools.hpp>
#include <option/has_indx.h>
#include <option/has_wastebin_fill_tracking.h>

using ScreenMenuWastebin_ = ScreenMenu<GuiDefaults::MenuFooter, MI_RETURN,
#if HAS_WASTEBIN_FILL_TRACKING()
    MI_NOZZLE_CLEANER_FILL,
    MI_NOZZLE_CLEANER_PELLETS,
    MI_NOZZLE_CLEANER_EMPTY_WASTEBIN,
    MI_NOZZLE_CLEANER_CAPACITY,
    MI_NOZZLE_CLEANER_AUTOPAUSE,
#else
    MI_NOZZLE_CLEANER_PURGES,
    MI_NOZZLE_CLEANER_RESET_PURGES,
#endif
#if HAS_INDX()
    MI_NOZZLE_CLEANER_X_OFFSET,
    MI_NOZZLE_CLEANER_Y_OFFSET,
#endif
    MI_ALWAYS_HIDDEN>;

class ScreenMenuWastebin : public ScreenMenuWastebin_ {
public:
    ScreenMenuWastebin()
        : ScreenMenuWastebin_(_("NOZZLE CLEANER")) {}
};

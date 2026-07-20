#pragma once

#include "screen_menu.hpp"
#include "WindowMenuItems.hpp"
#include "MItem_menus.hpp"
#include "screen_filebrowser.hpp"
#include "media_state.hpp"
#include <img_resources.hpp>

class MI_STORAGE_USB : public MI_SCREEN_BASE {
public:
    MI_STORAGE_USB()
        : MI_SCREEN_BASE(ScreenFactory::ScreenWithArg<screen_filebrowser_data_t>(storage::Type::usb), N_("USB"), &img::folder_full_16x16) {}
};

class MI_STORAGE_INTERNAL : public MI_SCREEN_BASE {
public:
    MI_STORAGE_INTERNAL()
        : MI_SCREEN_BASE(ScreenFactory::ScreenWithArg<screen_filebrowser_data_t>(storage::Type::internal), N_("Internal"), &img::folder_full_16x16) {}
};

using ScreenMenuStorageSelection__ = ScreenMenu<GuiDefaults::MenuFooter, MI_RETURN, MI_STORAGE_USB, MI_STORAGE_INTERNAL>;

class ScreenMenuStorageSelection : public ScreenMenuStorageSelection__ {
public:
    constexpr static const char *label = N_("SELECT STORAGE");
    ScreenMenuStorageSelection();

protected:
    void windowEvent(window_t *sender, GUI_event_t event, void *param) override;

private:
    void update_usb_item(MediaState_t state);
};

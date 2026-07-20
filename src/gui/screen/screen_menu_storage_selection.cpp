#include "screen_menu_storage_selection.hpp"

#include "gui_media_events.hpp"

ScreenMenuStorageSelection::ScreenMenuStorageSelection()
    : ScreenMenuStorageSelection__(_(label)) {
    update_usb_item(GuiMediaEventsHandler::Get());
}

void ScreenMenuStorageSelection::update_usb_item(MediaState_t state) {
    Item<MI_STORAGE_USB>().set_enabled(state == MediaState_t::inserted);
}

void ScreenMenuStorageSelection::windowEvent(window_t *sender, GUI_event_t event, void *param) {
    switch (event) {
    case GUI_event_t::MEDIA:
        update_usb_item(MediaState_t(reinterpret_cast<int>(param)));
        break;
    case GUI_event_t::LOOP:
        // The MEDIA event can be missed during windowEvent recursion, keep
        // polling (same pattern as screen_filebrowser)
        update_usb_item(GuiMediaEventsHandler::Get());
        break;
    default:
        break;
    }
    ScreenMenuStorageSelection__::windowEvent(sender, event, param);
}

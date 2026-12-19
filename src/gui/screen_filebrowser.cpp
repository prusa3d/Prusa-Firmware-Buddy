#include "screen_filebrowser.hpp"

#include "config.h"
#include "stdlib.h"
#include "usb_host.h"
#include "cmsis_os.h"
#include "marlin_client.hpp"
#include "print_utils.hpp"
#include "ScreenHandler.hpp"
#include "i18n.h"
#include "gui_media_events.hpp"
#include <logging/log.hpp>
#include "img_resources.hpp"
#include <guiconfig/GuiDefaults.hpp>
#include <buddy/filename_defs.hpp>
#include <option/has_internal_storage_flash.h>
#if HAS_INTERNAL_STORAGE_FLASH()
    #include "screen/screen_menu_storage_selection.hpp"
#endif

#include "../Marlin/src/gcode/queue.h"
#include "../Marlin/src/gcode/lcd/M73_PE.h"

LOG_COMPONENT_REF(GUI);

screen_filebrowser_data_t::screen_filebrowser_data_t(storage::Type type)
    : screen_t()
    , header(this)
    , file_browser(this, GuiDefaults::RectScreenNoHeader, storage::root(type), GCodeInfo::getInstance().GetGcodeFilepath()) {
    header.SetIcon(&img::folder_full_16x16);
    header.SetText(_("PROJECTS"));

    CaptureNormalWindow(file_browser);
}

void screen_filebrowser_data_t::open() {
#if HAS_INTERNAL_STORAGE_FLASH()
    // The internal flash is always present, so USB being inserted means there
    // are two storages to pick from.
    if (marlin_vars().media_inserted) {
        Screens::Access()->Open(ScreenFactory::Screen<ScreenMenuStorageSelection>);
    } else {
        Screens::Access()->Open(ScreenFactory::ScreenWithArg<screen_filebrowser_data_t>(storage::Type::internal));
    }
#else
    Screens::Access()->Open(ScreenFactory::ScreenWithArg<screen_filebrowser_data_t>(storage::Type::usb));
#endif
}

void screen_filebrowser_data_t::windowEvent([[maybe_unused]] window_t *sender, GUI_event_t event, void *param) {
    switch (event) {
    case GUI_event_t::MEDIA:
        checkMissingMedia(MediaState_t(reinterpret_cast<int>(param)));
        break;
    case GUI_event_t::LOOP: // If media is removed during preprint, the even won't come
        checkMissingMedia(GuiMediaEventsHandler::Get());
        break;
    case GUI_event_t::CHILD_CLICK: {
        WindowFileBrowser::event_conversion_union un;
        un.pvoid = param;
        switch (un.action) {
        case WindowFileBrowser::event_conversion_union::Action::go_home:
            goHome();
            return;
        case WindowFileBrowser::event_conversion_union::Action::file_selected:
            printTheFile();
            return;
        }
    } break;
    default:
        break;
    }
}

void screen_filebrowser_data_t::checkMissingMedia(MediaState_t media_state) {
    // Only a browser rooted on removable media (USB) is affected by media loss;
    // internal storage is always present.
    if (storage::type(browser().get_root()) != storage::Type::usb) {
        return;
    }

    if (media_state == MediaState_t::removed) {
        browser().clear_first_visible_canonical();
        close_screen();
    }
}

void screen_filebrowser_data_t::printTheFile() {
    // save the top browser item
    browser().save_top_canonical();

    // Last component is a long name, which does not fit in an 8.3 path buffer.
    std::array<char, filename_defs::hybrid_path_buffer_size> path;
    const auto written = browser().WriteNameToPrint(path.data(), path.size());
    if (written < 0 || static_cast<size_t>(written) >= path.size()) {
        log_error(GUI, "Failed to prepare file path for print");
        return;
    }
    marlin_client::print_start(path.data());
}

void screen_filebrowser_data_t::goHome() {
    browser().clear_first_visible_canonical();
    close_screen();
}

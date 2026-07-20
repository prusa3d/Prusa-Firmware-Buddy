#pragma once
#include "gui.hpp"
#include <window_filebrowser.hpp>
#include "window_header.hpp"
#include "screen.hpp"
#include "window_dlg_wait.hpp"
#include <buddy/storage.hpp>

class screen_filebrowser_data_t : public screen_t {
    window_header_t header;
    WindowExtendedMenu<WindowFileBrowser> file_browser;

    inline WindowFileBrowser &browser() {
        return file_browser.menu;
    }

    void printTheFile();
    void goHome();

    /**
     * @brief Check if media is removed and close filebrowser.
     * @param media_state media state from event or from global state
     */
    void checkMissingMedia(MediaState_t media_state);

public:
    /// @param type storage to browse
    screen_filebrowser_data_t(storage::Type type);

    /// Opens the file browser. If more than one storage is available a storage
    /// selection screen is shown first; otherwise the browser opens directly on
    /// the only storage.
    static void open();

protected:
    virtual void windowEvent(window_t *sender, GUI_event_t event, void *param) override;
};

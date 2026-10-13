/// @file
#include <gui/screen_menu_network.hpp>

#include <gui/img_resources.hpp>
#include <lang/i18n.h>

ScreenMenuNetwork::ScreenMenuNetwork()
    : ScreenMenuNetworkBase {
        _("NETWORK"),
        &img::settings_16x16,
    } {}

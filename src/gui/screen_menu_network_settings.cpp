/// @file
#include <gui/screen_menu_network_settings.hpp>

#include <lang/i18n.h>

ScreenMenuEthernetSettings::ScreenMenuEthernetSettings()
    : ScreenMenuEthernetSettingsBase {
        _("ETHERNET SETTINGS"),
    } {}

#if HAS_ESP()
ScreenMenuWifiSettings::ScreenMenuWifiSettings()
    : ScreenMenuWifiSettingsBase {
        _("WI-FI SETTINGS"),
    } {}
#endif

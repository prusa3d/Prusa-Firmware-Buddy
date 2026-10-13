/// @file
#include <gui/screen_menu_network_settings.hpp>

#include <gui/img_resources.hpp>
#include <lang/i18n.h>

ScreenMenuEthernetSettings::ScreenMenuEthernetSettings()
    : ScreenMenuEthernetSettingsBase {
        _("ETHERNET SETTINGS"),
        &img::lan_16x16,
    } {}

#if HAS_ESP()
ScreenMenuWifiSettings::ScreenMenuWifiSettings()
    : ScreenMenuWifiSettingsBase {
        _("WI-FI SETTINGS"),
        &img::wifi_16x16,
    } {}
#endif

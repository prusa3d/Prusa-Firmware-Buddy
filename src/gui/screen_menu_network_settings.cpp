/// @file
#include <gui/screen_menu_network_settings.hpp>

#include <lang/i18n.h>

ScreenMenuEthernetSettings::ScreenMenuEthernetSettings()
    : ScreenMenuEthernetSettingsBase(_(label)) {
}

#if HAS_ESP()
ScreenMenuWifiSettings::ScreenMenuWifiSettings()
    : ScreenMenuWifiSettingsBase(_(label)) {
}
#endif

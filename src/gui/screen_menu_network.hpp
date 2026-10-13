/// @file
#pragma once

#include <gui/MItem_menus.hpp>
#include <gui/MItem_network.hpp>
#include <gui/screen_menu.hpp>
#include <guitypes.hpp>
#include <lang/i18n.h>
#include <option/buddy_enable_connect.h>
#include <option/has_esp.h>
#include <printers.h>
#include <WindowMenuItems.hpp>

using ScreenMenuNetwork__ = ScreenMenu<EFooter::Off,
    MI_RETURN,
#if HAS_ESP()
    MI_NET_INTERFACE_t,
#endif
    MI_NETWORK_STATUS,
#if HAS_ESP()
    MI_WIFI_SETTINGS,
#endif
    MI_ETH_SETTINGS,
#if BUDDY_ENABLE_CONNECT()
    MI_PRUSA_CONNECT,
#endif
#if !PRINTER_IS_PRUSA_iX()
    MI_PRUSALINK,
#endif
    MI_METRICS_SETTINGS>;

class ScreenMenuNetwork : public ScreenMenuNetwork__ {
public:
    constexpr static const char *label = N_("NETWORK");

    ScreenMenuNetwork();
};

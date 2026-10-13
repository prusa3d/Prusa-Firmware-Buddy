/// @file
#pragma once

#include <gui/basic_screen_menu.hpp>
#include <gui/MItem_menus.hpp>
#include <gui/MItem_network.hpp>
#include <lang/i18n.h>
#include <option/buddy_enable_connect.h>
#include <option/has_esp.h>
#include <printers.h>

using ScreenMenuNetworkBase = BasicScreenMenu<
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

class ScreenMenuNetwork final : public ScreenMenuNetworkBase {
public:
    constexpr static const char *label = N_("NETWORK");

    ScreenMenuNetwork();
};

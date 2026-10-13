/// @file
#pragma once

#include <gui/MItem_network.hpp>
#include <gui/screen_menu.hpp>
#include <guitypes.hpp>
#include <lang/i18n.h>
#include <netdev.h>
#include <option/has_esp.h>
#include <WindowMenuItems.hpp>

// ------------------- ETHERNET -----------------------
using ScreenMenuEthernetSettings_ = ScreenMenu<EFooter::Off, MI_RETURN, //
    WMI_NET<MI_NET_IP, NETDEV_ETH_ID>,
    WMI_NET<MI_IP4_ADDR, NETDEV_ETH_ID>,
    WMI_NET<MI_IP4_NMSK, NETDEV_ETH_ID>,
    WMI_NET<MI_IP4_GWAY, NETDEV_ETH_ID>,
    MI_HOSTNAME,
    WMI_NET<MI_MAC_ADDR, NETDEV_ETH_ID> //
    >;

class ScreenMenuEthernetSettings final : public ScreenMenuEthernetSettings_ {
    constexpr static const char *label = N_("ETHERNET SETTINGS");

public:
    ScreenMenuEthernetSettings();
};

#if HAS_ESP()
// ------------------------ WIFI -----------------------------------
using ScreenMenuWifiSettings_ = ScreenMenu<EFooter::Off, MI_RETURN, //
    MI_WIFI_STATUS_t,
    MI_WIFI_SIGNAL_t,
    MI_WIFI_SSID, MI_WIFI_SETUP,
    WMI_NET<MI_NET_IP, NETDEV_ESP_ID>,
    WMI_NET<MI_IP4_ADDR, NETDEV_ESP_ID>,
    WMI_NET<MI_IP4_NMSK, NETDEV_ESP_ID>,
    WMI_NET<MI_IP4_GWAY, NETDEV_ESP_ID>,
    MI_HOSTNAME,
    WMI_NET<MI_MAC_ADDR, NETDEV_ESP_ID> //
    >;

class ScreenMenuWifiSettings final : public ScreenMenuWifiSettings_ {
    constexpr static const char *label = N_("WI-FI SETTINGS");

public:
    ScreenMenuWifiSettings();
};
#endif

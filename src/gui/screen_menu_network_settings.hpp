/// @file
#pragma once

#include <gui/basic_screen_menu.hpp>
#include <gui/MItem_network.hpp>
#include <lang/i18n.h>
#include <netdev.h>
#include <option/has_esp.h>

using ScreenMenuEthernetSettingsBase = BasicScreenMenu<
    WMI_NET<MI_NET_IP, NETDEV_ETH_ID>,
    WMI_NET<MI_IP4_ADDR, NETDEV_ETH_ID>,
    WMI_NET<MI_IP4_NMSK, NETDEV_ETH_ID>,
    WMI_NET<MI_IP4_GWAY, NETDEV_ETH_ID>,
    MI_HOSTNAME,
    WMI_NET<MI_MAC_ADDR, NETDEV_ETH_ID>>;

class ScreenMenuEthernetSettings final : public ScreenMenuEthernetSettingsBase {
    constexpr static const char *label = N_("ETHERNET SETTINGS");

public:
    ScreenMenuEthernetSettings();
};

#if HAS_ESP()
using ScreenMenuWifiSettingsBase = BasicScreenMenu<
    MI_WIFI_STATUS_t,
    MI_WIFI_SIGNAL_t,
    MI_WIFI_SSID, MI_WIFI_SETUP,
    WMI_NET<MI_NET_IP, NETDEV_ESP_ID>,
    WMI_NET<MI_IP4_ADDR, NETDEV_ESP_ID>,
    WMI_NET<MI_IP4_NMSK, NETDEV_ESP_ID>,
    WMI_NET<MI_IP4_GWAY, NETDEV_ESP_ID>,
    MI_HOSTNAME,
    WMI_NET<MI_MAC_ADDR, NETDEV_ESP_ID>>;

class ScreenMenuWifiSettings final : public ScreenMenuWifiSettingsBase {
    constexpr static const char *label = N_("WI-FI SETTINGS");

public:
    ScreenMenuWifiSettings();
};
#endif

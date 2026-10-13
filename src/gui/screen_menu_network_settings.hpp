/// @file
#pragma once

#include <common/meta_utils.hpp>
#include <gui/basic_screen_menu.hpp>
#include <gui/MItem_network.hpp>
#include <netdev.h>
#include <option/has_esp.h>

using ScreenMenuEthernetSettingsBase = BasicScreenMenu<
    WithConstructorArgs<MI_NET_IP, NETDEV_ETH_ID>,
    WithConstructorArgs<MI_IP4_ADDR, NETDEV_ETH_ID>,
    WithConstructorArgs<MI_IP4_NMSK, NETDEV_ETH_ID>,
    WithConstructorArgs<MI_IP4_GWAY, NETDEV_ETH_ID>,
    MI_HOSTNAME,
    WithConstructorArgs<MI_MAC_ADDR, NETDEV_ETH_ID>>;

class ScreenMenuEthernetSettings final : public ScreenMenuEthernetSettingsBase {
public:
    ScreenMenuEthernetSettings();
};

#if HAS_ESP()
using ScreenMenuWifiSettingsBase = BasicScreenMenu<
    MI_WIFI_STATUS_t,
    MI_WIFI_SIGNAL_t,
    MI_WIFI_SSID,
    MI_WIFI_SETUP,
    WithConstructorArgs<MI_NET_IP, NETDEV_ESP_ID>,
    WithConstructorArgs<MI_IP4_ADDR, NETDEV_ESP_ID>,
    WithConstructorArgs<MI_IP4_NMSK, NETDEV_ESP_ID>,
    WithConstructorArgs<MI_IP4_GWAY, NETDEV_ESP_ID>,
    MI_HOSTNAME,
    WithConstructorArgs<MI_MAC_ADDR, NETDEV_ESP_ID>>;

class ScreenMenuWifiSettings final : public ScreenMenuWifiSettingsBase {
public:
    ScreenMenuWifiSettings();
};
#endif

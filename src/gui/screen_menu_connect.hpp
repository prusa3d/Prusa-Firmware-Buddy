/// @file
#pragma once

#include <gui/screen_menu.hpp>
#include <guitypes.hpp>
#include <i_window_menu_item.hpp>
#include <lang/i18n.h>
#include <WindowMenuInfo.hpp>
#include <WindowMenuItems.hpp>

class MI_CONNECT_ENABLED : public WI_ICON_SWITCH_OFF_ON_t {
    constexpr static const char *label = N_("Enabled");

public:
    MI_CONNECT_ENABLED();

    void Loop() override;

protected:
    virtual void OnChange(size_t old_index) override;
};

class MI_CONNECT_STATUS : public WI_INFO_t {
    constexpr static const char *const label = N_("Status");

public:
    MI_CONNECT_STATUS();

    void Loop() override;
};

class MI_CONNECT_ERROR : public WI_INFO_t {
    constexpr static const char *const label = N_("Error");

public:
    MI_CONNECT_ERROR();

    void Loop() override;
};

class MI_CONNECT_HOST : public WiInfo<32> {
    static constexpr const char *label = N_("Hostname");

public:
    MI_CONNECT_HOST();

    void Loop();
};

class MI_CONNECT_LOAD_SETTINGS : public IWindowMenuItem {
    static constexpr const char *const label = N_("Load Settings");

public:
    MI_CONNECT_LOAD_SETTINGS();

protected:
    virtual void click(IWindowMenu &window_menu) override;
};

class MI_CONNECT_REGISTER : public IWindowMenuItem {
    static constexpr const char *const label = N_("Add Printer to Connect");

public:
    MI_CONNECT_REGISTER();

protected:
    virtual void click(IWindowMenu &window_menu) override;
};

using ScreenMenuConnect__ = ScreenMenu<EFooter::Off, MI_RETURN, MI_CONNECT_ENABLED, MI_CONNECT_STATUS, MI_CONNECT_ERROR, MI_CONNECT_HOST, MI_CONNECT_REGISTER, MI_CONNECT_LOAD_SETTINGS>;

class ScreenMenuConnect : public ScreenMenuConnect__ {

public:
    constexpr static const char *label = "PRUSA CONNECT";
    ScreenMenuConnect();
};

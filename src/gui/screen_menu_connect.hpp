/// @file
#pragma once

#include <gui/basic_screen_menu.hpp>
#include <i_window_menu_item.hpp>
#include <WindowMenuInfo.hpp>
#include <WindowMenuItems.hpp>

class MI_CONNECT_ENABLED : public WI_ICON_SWITCH_OFF_ON_t {
public:
    MI_CONNECT_ENABLED();

    void Loop() override;

protected:
    virtual void OnChange(size_t old_index) override;
};

class MI_CONNECT_STATUS : public WI_INFO_t {
public:
    MI_CONNECT_STATUS();

    void Loop() override;
};

class MI_CONNECT_ERROR : public WI_INFO_t {
public:
    MI_CONNECT_ERROR();

    void Loop() override;
};

class MI_CONNECT_HOST : public WiInfo<32> {
public:
    MI_CONNECT_HOST();

    void Loop();
};

class MI_CONNECT_LOAD_SETTINGS : public IWindowMenuItem {
public:
    MI_CONNECT_LOAD_SETTINGS();

protected:
    virtual void click(IWindowMenu &window_menu) override;
};

class MI_CONNECT_REGISTER : public IWindowMenuItem {
public:
    MI_CONNECT_REGISTER();

protected:
    virtual void click(IWindowMenu &window_menu) override;
};

using ScreenMenuConnectBase = BasicScreenMenu<
    MI_CONNECT_ENABLED,
    MI_CONNECT_STATUS,
    MI_CONNECT_ERROR,
    MI_CONNECT_HOST,
    MI_CONNECT_REGISTER,
    MI_CONNECT_LOAD_SETTINGS>;

class ScreenMenuConnect final : public ScreenMenuConnectBase {
public:
    ScreenMenuConnect();
};

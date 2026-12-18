// screen_printing_serial.hpp
#pragma once
#include "ScreenPrintingModel.hpp"
#include "gui.hpp"
#include "window_header.hpp"
#include "status_footer.hpp"
#include "window_text.hpp"
#include "window_print_progress.hpp"
#include <feature/print_status_message/print_status_message_guard.hpp>
#include <array>

class screen_printing_serial_data_t : public ScreenPrintingModel {
    static constexpr const char *caption = N_("SERIAL PRINTING");

    window_icon_t octo_icon;
    WindowPrintProgress w_progress;
    WindowNumbPrintProgress w_progress_txt;
    window_text_t w_etime_label;
    window_text_t w_etime_value;
    window_text_t message_popup;

    std::array<char, 24> w_etime_value_buffer {};
    uint32_t last_time_to_end;
    uint16_t last_print_speed;
    bool has_progress;

    PrintStatusMessage current_message;
    std::array<char, 256> message_text {};

    int last_tick;
    enum class connection_state_t { connected,
        disconnect,
        disconnect_ask,
        disconnecting,
        disconnected };
    connection_state_t connection;

    marlin_server::State last_state;

public:
    screen_printing_serial_data_t();

protected:
    virtual void windowEvent(window_t *sender, GUI_event_t event, void *param) override;

private:
    void update_progress_and_message();
    virtual void stopAction() override;
    virtual void pauseAction() override;
    virtual void tuneAction() override;
};

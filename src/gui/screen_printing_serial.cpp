#include "screen_printing_serial.hpp"
#include "config.h"
#include "marlin_client.hpp"
#include <common/marlin_vars.hpp>
#include "filament.hpp"
#include "i18n.h"
#include "ScreenHandler.hpp"
#include "odometer.hpp"
#include "config_features.h"
#include "window_icon.hpp"
#include "screen_menu_tune.hpp"
#include "screen_printing_end_result.hpp"
#include "print_time_module.hpp"
#include "img_resources.hpp"
#include <guiconfig/guiconfig.h>
#include <serial_printing.hpp>
#include <option/has_crash_detection.h>
#include <utils/string_builder.hpp>
#include <feature/print_status_message/print_status_message_mgr.hpp>
#include <feature/print_status_message/print_status_message_formatter_buddy.hpp>

#if HAS_CRASH_DETECTION()
    #include "../Marlin/src/feature/prusa/crash_recovery.hpp"
#endif

namespace {
constexpr Rect16 octo_icon_centered_rect(
    (GuiDefaults::ScreenWidth - img::serial_printing_172x138.w) / 2,
    GuiDefaults::RectScreenBody.Top(),
    img::serial_printing_172x138.w,
    img::serial_printing_172x138.h);

#if HAS_MINI_DISPLAY()
constexpr Rect16 progress_rect(10, 70, GuiDefaults::RectScreen.Width() - 2 * 10, 16);
constexpr Rect16 progress_txt_rect(10, 86, GuiDefaults::RectScreen.Width() - 2 * 10, 30);
constexpr Rect16 etime_label_rect(10, 128, GuiDefaults::RectScreen.Width() - 2 * 10, 20);
constexpr Rect16 etime_value_rect(10, 148, GuiDefaults::RectScreen.Width() - 2 * 10, 24);
constexpr Rect16 message_popup_rect(10, 128, GuiDefaults::RectScreen.Width() - 2 * 10, 48);
#elif HAS_LARGE_DISPLAY()
constexpr int16_t side_margin = 20;
constexpr int16_t status_x = side_margin + img::serial_printing_172x138.w + side_margin;
constexpr uint16_t status_w = GuiDefaults::ScreenWidth - status_x - side_margin;
constexpr Rect16 octo_icon_side_rect(side_margin, 39, img::serial_printing_172x138.w, img::serial_printing_172x138.h);
constexpr Rect16 progress_rect(status_x, 48, status_w, 16);
constexpr Rect16 progress_txt_rect(status_x, 70, status_w, 54);
constexpr Rect16 etime_label_rect(status_x, 130, status_w, 18);
constexpr Rect16 etime_value_rect(status_x, 148, status_w, 23);
constexpr Rect16 message_popup_rect(status_x, 130, status_w, 48);
#endif
} // namespace

screen_printing_serial_data_t::screen_printing_serial_data_t()
    : ScreenPrintingModel(_(caption))
    , octo_icon(this, octo_icon_centered_rect, &img::serial_printing_172x138)
    , w_progress(this, progress_rect)
    , w_progress_txt(this, progress_txt_rect)
    , w_etime_label(this, etime_label_rect, is_multiline::no)
    , w_etime_value(this, etime_value_rect, is_multiline::no)
    , message_popup(this, message_popup_rect, is_multiline::yes)
    , last_time_to_end(marlin_server::TIME_TO_END_INVALID)
    , last_print_speed(100)
    , has_progress(false)
    , last_tick(0)
    , connection(connection_state_t::connected)
    , last_state(marlin_server::State::Aborted) {
    ClrMenuTimeoutClose();
    SetOnSerialClose();

    octo_icon.Disable();
    octo_icon.Unshadow();

    w_progress_txt.set_font(EndResultBody::progress_font);
    w_etime_label.set_font(Font::small);
    w_etime_label.SetText(_(PrintTime::EN_STR_COUNTDOWN));
    w_etime_value.SetPadding({ 0, 2, 0, 2 });
    w_etime_value.SetTextColor(GuiDefaults::COLOR_VALUE_VALID);

#if HAS_MINI_DISPLAY()
    w_progress_txt.SetAlignment(Align_t::Center());
    w_etime_label.SetAlignment(Align_t::Center());
    w_etime_value.SetAlignment(Align_t::Center());
    w_etime_value.set_font(Font::small);
#elif HAS_LARGE_DISPLAY()
    w_progress_txt.SetAlignment(Align_t::LeftTop());
    w_etime_label.SetAlignment(Align_t::LeftBottom());
    w_etime_label.SetTextColor(COLOR_SILVER);
    w_etime_value.SetAlignment(Align_t::LeftBottom());
    w_etime_value.set_font(Font::normal);
#endif

    message_popup.set_visible(false);
    message_popup.SetAlignment(Align_t::LeftTop());
    message_popup.SetPadding({ 0, 2, 0, 2 });

    w_progress.set_visible(false);
    w_progress_txt.set_visible(false);
    w_etime_label.set_visible(false);
    w_etime_value.set_visible(false);

    update_progress_and_message();

    SetButtonIconAndLabel(BtnSocket::Right, BtnRes::Disconnect, LabelRes::Stop);
}

void screen_printing_serial_data_t::update_progress_and_message() {
    const auto new_msg = print_status_message().current_message();
    if (new_msg.message != current_message) {
        decltype(message_text) new_text;
        StringBuilder sb(new_text);
        PrintStatusMessageFormatterBuddy::format(sb, new_msg.message);
        if (strcmp(message_text.data(), new_text.data())) {
            strlcpy(message_text.data(), new_text.data(), message_text.size());
            message_popup.SetText(string_view_utf8::MakeRAM(message_text.data()));
            message_popup.Invalidate();
        }

        current_message = new_msg.message;
        message_popup.set_visible(bool(new_msg));
    }

    const uint32_t time_to_end = marlin_vars().time_to_end.get();
    const uint16_t print_speed = marlin_vars().print_speed.get();
    const bool time_valid = (time_to_end != marlin_server::TIME_TO_END_INVALID) && (time_to_end <= 60 * 60 * 24 * 365);

    if (time_valid || marlin_vars().sd_percent_done > 0) {
        has_progress = true;
    }

    if (time_valid && (time_to_end != last_time_to_end || print_speed != last_print_speed)) {
        PrintTime::print_formatted_duration(time_to_end, w_etime_value_buffer);
        if (print_speed != 100) {
            strlcat(w_etime_value_buffer.data(), "?", w_etime_value_buffer.size());
        }
        w_etime_value.SetText(string_view_utf8::MakeRAM(w_etime_value_buffer.data()));
        w_etime_value.Invalidate();
        last_time_to_end = time_to_end;
        last_print_speed = print_speed;
    } else if (!time_valid) {
        last_time_to_end = marlin_server::TIME_TO_END_INVALID;
    }

    const bool msg_visible = message_popup.IsVisible();
    w_progress.set_visible(has_progress);
    w_progress_txt.set_visible(has_progress);
    w_etime_label.set_visible(time_valid && !msg_visible);
    w_etime_value.set_visible(time_valid && !msg_visible);
#if HAS_LARGE_DISPLAY()
    const Rect16 target_rect = (has_progress || msg_visible) ? octo_icon_side_rect : octo_icon_centered_rect;
    if (octo_icon.GetRect() != target_rect) {
        Invalidate(octo_icon.GetRect());
        octo_icon.SetRect(target_rect);
        octo_icon.Invalidate();
    }
#else
    octo_icon.set_visible(!has_progress && !msg_visible);
#endif
}

void screen_printing_serial_data_t::windowEvent(window_t *sender, GUI_event_t event, void *param) {
    marlin_server::State state = marlin_vars().print_state;

    if (state != last_state) {
        switch (state) {
        case marlin_server::State::Paused:
            // print is paused -> show resume button
            SetButtonIconAndLabel(BtnSocket::Middle, BtnRes::Resume, LabelRes::Resume);
            EnableButton(BtnSocket::Middle);
            break;
        case marlin_server::State::Printing:
            // print is running -> show pause button
            SetButtonIconAndLabel(BtnSocket::Middle, BtnRes::Pause, LabelRes::Pause);
            EnableButton(BtnSocket::Middle);
            break;
        default:
            // Any other state means printer pausing or resuming, so just wait for this to finish
            DisableButton(BtnSocket::Middle);
            break;
        }

        last_state = state;
    }

    if (event == GUI_event_t::LOOP) {
        update_progress_and_message();
    }

    ScreenPrintingModel::windowEvent(sender, event, param);
}

void screen_printing_serial_data_t::tuneAction() {
    Screens::Access()->Open(ScreenFactory::Screen<ScreenMenuTune>);
}

void screen_printing_serial_data_t::pauseAction() {
    // pause or resume button, depenging on what state we are in
    marlin_server::State state = marlin_vars().print_state;
    switch (state) {
    case marlin_server::State::Paused:
        marlin_client::print_resume();
        break;
    case marlin_server::State::Printing:
        marlin_client::print_pause();
        break;
    default:
        break;
    }
}

void screen_printing_serial_data_t::stopAction() {
    if (MsgBoxWarning(_("Are you sure to stop this printing?"), Responses_YesNo, 1)
        != Response::Yes) {
        return;
    }

    // abort print, disable button and wait for screen to close from marlin server
    marlin_client::print_abort();
    DisableButton(BtnSocket::Right);
}

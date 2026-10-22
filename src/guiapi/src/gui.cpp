// gui.cpp
#include <stdlib.h>

#include "display.hpp"
#include "gui.hpp"
#include "ScreenHandler.hpp"
#include "sound.hpp"
#include "IDialog.hpp"
#include "Jogwheel.hpp"
#include "ScreenShot.hpp"
#include "gui_media_events.hpp"
#include <feature/activity_tracker/activity_tracker.hpp>
#include "gui_invalidate.hpp"
#include "knob_event.hpp"
#include "marlin_client.hpp"
#include <timing.h>
#include <utils/timing/rate_limiter.hpp>
#include <logging/log.hpp>
#include "display_hw_checks.hpp"

#include <option/has_anfc.h>
#if HAS_ANFC()
    #include <screen/openprinttag/opt_gui_manager.hpp>
#endif

#include <option/has_leds.h>
#if HAS_LEDS()
    #include <leds/led_manager.hpp>
#endif

#include <option/has_touch.h>
#if HAS_TOUCH()
    #include <hw/touchscreen/touchscreen.hpp>
#endif

#include <option/has_door_sensor.h>
#if HAS_DOOR_SENSOR()
    #include <buddy/door_sensor.hpp>
#endif

#include <config_store/store_instance.hpp>
#include <guiconfig/guiconfig.h>

#if HAS_MINI_DISPLAY()
    #include "st7789v.hpp"
#endif

#if HAS_SELFTEST()
    #include <gui/screen_menu_selftest_snake.hpp>
#endif

LOG_COMPONENT_REF(GUI);
LOG_COMPONENT_REF(Touch);

static bool gui_invalid = false;

constexpr padding_ui8_t GuiDefaults::Padding;
constexpr Rect16 GuiDefaults::RectHeader;
constexpr Rect16 GuiDefaults::RectScreenBody;
constexpr Rect16 GuiDefaults::RectScreen;
constexpr Rect16 GuiDefaults::RectScreenNoFoot;
constexpr Rect16 GuiDefaults::RectScreenNoHeader;
constexpr Rect16 GuiDefaults::RectFooter;

static const constexpr uint32_t GUI_DELAY_MIN = 1;
static const constexpr uint32_t GUI_DELAY_MAX = 10;
static const constexpr uint8_t GUI_DELAY_LOOP = 100;
static const constexpr uint32_t GUI_DELAY_REDRAW = 40; // 40 ms => 25 fps

static RateLimiter<uint32_t> gui_roll_timer(txtroll_t::GetBaseTick());
static RateLimiter<uint32_t> gui_loop_timer(GUI_DELAY_LOOP);
static RateLimiter<uint32_t> gui_redraw_timer(GUI_DELAY_REDRAW);

void gui_init(void) {
    display::init();

// select jogwheel type by measured 'reset delay'
// original displays with 15 position encoder returns values 1-2 (short delay - no capacitor)
// new displays with MK3 encoder returns values around 16000 (long delay - 100nF capacitor)
#if HAS_MINI_DISPLAY()
    // run-time jogwheel type detection decides which type of jogwheel device has (each type has different encoder behaviour)
    jogwheel.SetJogwheelType(st7789v_reset_delay);
#else
    jogwheel.SetJogwheelType(0);
#endif
}

void gui_handle_jogwheel() {
    BtnState_t btn_ev;
    bool is_btn = jogwheel.ConsumeButtonEvent(btn_ev);
    int32_t encoder_diff = jogwheel.ConsumeEncoderDiff();

    if (encoder_diff != 0 || is_btn) {
        gui::knob::EventEncoder(encoder_diff);

        if (is_btn) {
            gui::knob::EventClick(btn_ev);
        }
    }
}

#if HAS_TOUCH()
void gui_handle_touch() {
    if (!touchscreen.is_enabled()) {
        return;
    }

    touchscreen.update();

    const auto touch_event = touchscreen.get_event();
    if (!touch_event) {
        return;
    }

    // we clicked on something, does not really matter on what we clicked
    // we must notify serve to so it knows user is doing something and resets menu timeout, heater timeout ...
    Screens::Access()->ResetTimeout();

    if (touch_event.type == GUI_event_t::TOUCH_CLICK) {
        sound::play(SoundType::button_echo);
        marlin_client::notify_server_about_knob_click();
    }

    event_conversion_union event_data {
        .point = {
            .x = touch_event.pos_x,
            .y = touch_event.pos_y,
        }
    };

    // Determine if we should propagate the event only to the captured window or globally as a screen event
    const bool propagate_as_screen_event = (touch_event.type != GUI_event_t::TOUCH_CLICK);

    if (propagate_as_screen_event) {
        Screens::Access()->ScreenEvent(nullptr, touch_event.type, event_data.pvoid);
    }

    else if (window_t *captured_window = Screens::Access()->Get()->GetCapturedWindow(); captured_window && captured_window->get_rect_for_touch().Contain(event_data.point)) {
        captured_window->WindowEvent(captured_window, touch_event.type, event_data.pvoid);
    }
}
#endif

void gui_redraw(void) {
    const uint32_t now = ticks_ms();

    if (gui_loop_timer.check(now)) {
        Screens::Access()->ScreenEvent(nullptr, GUI_event_t::LOOP, 0);
    }

    if (txtroll_t::HasInstance() && gui_roll_timer.check(now)) {
        Screens::Access()->ScreenEvent(nullptr, GUI_event_t::TEXT_ROLL, nullptr);
    }

    bool should_sleep = true;
    if (gui_invalid) {
        if (gui_redraw_timer.check(now)) {
            Screens::Access()->Draw();
            gui_invalid = false;
            should_sleep = false;
        }
    }

    if (should_sleep) {
        uint32_t sleep = std::clamp(gui_redraw_timer.remaining_cooldown(now), GUI_DELAY_MIN, GUI_DELAY_MAX);
        osDelay(sleep);
    }
}

// at least one window is invalid
void gui_invalidate(void) {
    gui_invalid = true;
}

void gui_validate() {
    gui_invalid = false;
}

static uint8_t guiloop_nesting = 0;
uint8_t gui_get_nesting(void) {
    return guiloop_nesting;
}

void gui_reset_loop_timer() {
    gui_loop_timer.reset();
}

void gui_bare_loop() {
    ++guiloop_nesting;

    lcd::bare_communication_check();
    gui_handle_jogwheel();

    gui_redraw();

    --guiloop_nesting;
}

void gui_loop(void) {
    ++guiloop_nesting;
    lcd::communication_check();
    gui_handle_jogwheel();

#if HAS_DOOR_SENSOR()
    // An open door means someone is at the printer
    if (buddy::door_sensor().state() == buddy::DoorSensor::State::door_open) {
        buddy::ActivityTracker::instance().activity_ping();
    }
#endif

#if HAS_LEDS()
    leds::LEDManager::instance().update();
#endif

#if HAS_TOUCH()
    gui_handle_touch();
#endif

    MediaState_t media_state = MediaState_t::unknown;
    if (GuiMediaEventsHandler::ConsumeSent(media_state)) {
        switch (media_state) {
        case MediaState_t::inserted:
        case MediaState_t::removed:
            buddy::ActivityTracker::instance().activity_ping();
            Screens::Access()->ScreenEvent(nullptr, GUI_event_t::MEDIA, (void *)int(media_state));
            break;
        default:
            break;
        }
    }

    gui_redraw();
    GuiMediaEventsHandler::Tick();

#if HAS_SELFTEST()
    if (marlin_client::event_clr(marlin_server::Event::RequestCalibrationsScreen)) {
        Screens::Access()->Open<ScreenMenuSTSCalibrations>();
    }
#endif

#if HAS_ANFC()
    buddy::openprinttag::gui_loop_opt();
#endif

    --guiloop_nesting;
}

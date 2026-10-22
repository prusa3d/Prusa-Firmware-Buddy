#include "leds/side_strip_handler.hpp"
#include <feature/light_dimming/light_dimmer.hpp>
#include <led_animation_controller/simple_transition_controller.hpp>
#include <config_store/store_instance.hpp>
#include <timing.h>

namespace leds {

static SimpleTransitionController &controller_instance() {
    static SimpleTransitionController instance;
    return instance;
}

SideStripHandler &SideStripHandler::instance() {
    static SideStripHandler instance;
    return instance;
}

SideStripHandler::SideStripHandler() {
    load_config();
}

void SideStripHandler::set_custom_color(ColorRGBW color, uint32_t duration_ms, uint32_t transition_ms) {
    std::lock_guard lock(mutex);
    custom_color.emplace(color, ticks_ms(), duration_ms, transition_ms);
}

void SideStripHandler::update() {
    std::lock_guard lock(mutex);
    const uint32_t time_ms = ticks_ms();

    auto &controller = controller_instance();
    if (custom_color && time_ms - custom_color->start_ms < custom_color->duration_ms) {
        apply_state(SideStripState::custom_color);
    } else {
        custom_color.reset();
        apply_state(buddy::LightDimmer::instance().is_dimmed(buddy::DimDuringAlerts::yes) ? SideStripState::dimmed : SideStripState::active);
    }

    controller.update();
}

void SideStripHandler::load_config() {
    std::lock_guard lock(mutex);
    max_brightness = config_store().side_leds_max_brightness.get();
}

uint8_t SideStripHandler::get_max_brightness() const {
    std::lock_guard lock(mutex);
    return max_brightness;
}

void SideStripHandler::set_max_brightness(uint8_t value) {
    config_store().side_leds_max_brightness.set(value);
    std::lock_guard lock(mutex);
    max_brightness = value;
}

leds::ColorRGBW SideStripHandler::color() const {
    std::lock_guard lock(mutex);
    return controller_instance().color();
}

void SideStripHandler::apply_state(SideStripState state) {
    uint32_t duration;
    if (state == SideStripState::dimmed) {
        duration = buddy::LightDimmer::dim_down_ms;
    } else if (state == SideStripState::custom_color) {
        duration = custom_color->transition_ms;
    } else {
        duration = buddy::LightDimmer::dim_up_ms;
    }
    // The controller ignores a target it already has, so brightness changes need no tracking here
    controller_instance().set(get_color_for_state(state), duration);
}

ColorRGBW SideStripHandler::get_color_for_state(SideStripState state) {
    constexpr auto base_color = has_white_led() ? ColorRGBW(0, 0, 0, 255) : ColorRGBW(255, 255, 255);

    switch (state) {
    case SideStripState::dimmed:
        return base_color.clamp(buddy::LightDimmer::instance().get_dimmed_brightness());
    case SideStripState::active:
        return base_color.clamp(max_brightness);
    case SideStripState::custom_color:
        return ColorRGBW(custom_color->color);
    }
    return {};
}

} // namespace leds

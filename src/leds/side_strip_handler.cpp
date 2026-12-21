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

    constexpr uint32_t fade_ms = 500;
    constexpr auto base_color = has_white_led() ? ColorRGBW(0, 0, 0, 255) : ColorRGBW(255, 255, 255);
    const uint32_t now = ticks_ms();
    auto &controller = controller_instance();
    if (custom_color && now - custom_color->start_ms < custom_color->duration_ms) {
        controller.set(custom_color->color, custom_color->transition_ms);
    } else {
        // Keep a fixed target while activity wakes the idle dimmer. Following
        // its changing output would restart the transition on every frame.
        const bool fading = brightness_change_ms && now - *brightness_change_ms < fade_ms;
        const auto brightness = fading ? max_brightness : buddy::LightDimmer::instance().brightness(max_brightness, buddy::DimDuringAlerts::yes);
        const uint32_t transition_ms = custom_color ? custom_color->transition_ms : (fading ? fade_ms : 0);
        controller.set(base_color.clamp(brightness), transition_ms);
        if (!fading) {
            brightness_change_ms.reset();
        }
        custom_color.reset();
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
    if (max_brightness != value) {
        max_brightness = value;
        brightness_change_ms = ticks_ms();
    }
}

leds::ColorRGBW SideStripHandler::color() const {
    std::lock_guard lock(mutex);
    return controller_instance().color();
}

} // namespace leds

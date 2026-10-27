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

    auto &controller = controller_instance();
    if (custom_color && ticks_ms() - custom_color->start_ms < custom_color->duration_ms) {
        controller.set(custom_color->color, custom_color->transition_ms);
    } else {
        // The dimmer fades the light, the transition only eases a custom color out
        controller.set(light_color(), custom_color ? custom_color->transition_ms : 0);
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
    max_brightness = value;
}

leds::ColorRGBW SideStripHandler::color() const {
    std::lock_guard lock(mutex);
    return controller_instance().color();
}

ColorRGBW SideStripHandler::light_color() const {
    constexpr auto base_color = has_white_led() ? ColorRGBW(0, 0, 0, 255) : ColorRGBW(255, 255, 255);
    return base_color.clamp(buddy::LightDimmer::instance().brightness(max_brightness, buddy::DimDuringAlerts::yes));
}

} // namespace leds

#pragma once

#include <utils/timing/rate_limiter.hpp>
#include <option/has_light_dimming.h>

#include <atomic>
#include <cstdint>

namespace leds {

/**
 * @brief A class encapsulating handling of LEDs and other peripherals
 * connected to LED interfaces, like LCD backlight and XL enclosure fan.
 *
 * Takes care of updating the LED states and animations and passing the data
 * over to the Neopixel/ws2812 interfaces.
 */
class LEDManager {
public:
    static LEDManager &instance();

    void init();

    void update();

    /**
     * @brief Called from the power panic module to quickly turn off leds from the AC fault task.
     */
    void enter_power_panic();

    /// Brightness of the display backlight as the eye sees it, in percent
    uint8_t get_lcd_brightness() const;
    void set_lcd_brightness(uint8_t value);

    /// True while the display backlight is off
    bool is_lcd_off() const;

#if HAS_LIGHT_DIMMING()
    /// Whether the display dims down together with the lights
    bool get_lcd_dimming_enabled() const;
    void set_lcd_dimming_enabled(bool value);
#endif

private:
    void update_lcd_brightness();

    /// @param pwm 0 = off, 255 = full
    void set_lcd_backlight_pwm(uint8_t pwm);

    static constexpr uint32_t gui_delay_redraw = 40; // 40 ms => 25 fps
    RateLimiter<uint32_t> rate_limiter { gui_delay_redraw };
    freertos::Mutex power_panic_mutex;
    bool power_panic { false };

    // Cached from the config store, whose getter takes a mutex
    std::atomic<uint8_t> lcd_brightness_ = 100;

    std::atomic<bool> is_lcd_off_ = false;
#if HAS_LIGHT_DIMMING()
    std::atomic<bool> lcd_dimming_enabled_ = false;
#endif
};

}; // namespace leds

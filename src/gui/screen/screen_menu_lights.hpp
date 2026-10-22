/// @file
#pragma once

#include "MItem_tools.hpp"
#include <basic_screen_menu.hpp>
#include <option/has_leds.h>
#include <option/has_side_leds.h>
#include <option/has_light_dimming.h>
#include <option/has_toolchanger.h>

using ScreenMenuLightsBase = BasicScreenMenu<
#if HAS_LEDS()
    MI_LEDS_ENABLE,
#endif
#if HAS_TOOLCHANGER()
    MI_TOOL_LEDS_ENABLE,
#endif
#if HAS_SIDE_LEDS()
    MI_SIDE_LEDS_MAX_BRIGTHNESS,
#endif
#if HAS_LIGHT_DIMMING()
    MI_LIGHTS_DIMMING_MODE,
    MI_LIGHTS_DIMMED_BRIGHTNESS,
#endif
#if HAS_LEDS()
    MI_LCD_BRIGHTNESS,
#endif
#if HAS_LIGHT_DIMMING()
    MI_LCD_DIMMING_ENABLE,
#endif
    MI_ALWAYS_HIDDEN>;

class ScreenMenuLights final : public ScreenMenuLightsBase {
public:
    ScreenMenuLights();
};

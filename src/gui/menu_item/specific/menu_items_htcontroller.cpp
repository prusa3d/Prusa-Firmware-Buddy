#include "menu_items_htcontroller.hpp"

#include <common/marlin_client.hpp>
#include <feature/chamber/chamber.hpp>
#include <img_resources.hpp>
#include <numeric_input_config_common.hpp>

MI_HTCONTROLLER_HEATER_FAN::MI_HTCONTROLLER_HEATER_FAN()
    : WiSpin(0, numeric_input_config::percent_with_auto, _(label), &img::fan_16x16) {
    set_is_hidden(buddy::chamber().backend() != buddy::Chamber::Backend::htcontroller);

    const auto target = buddy::chamber().heater_fan_pwm();
    set_value(target.has_value() ? std::optional<float>(target->to_percent()) : std::nullopt);
}

void MI_HTCONTROLLER_HEATER_FAN::OnClick() {
    // Route through the G-code so that the menu and M106 behave the same
    if (const auto percent = value_opt()) {
        marlin_client::gcode_printf("M106 P9 S%u", PWM255::from_percent(static_cast<int8_t>(*percent)).value);
    } else {
        marlin_client::gcode("M106 P9 R");
    }
}

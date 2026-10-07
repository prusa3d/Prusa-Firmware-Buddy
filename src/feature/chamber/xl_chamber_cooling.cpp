#include "xl_chamber_cooling.hpp"

#include <algorithm>

namespace buddy {

XlChamberCooling::Output XlChamberCooling::step(const Input &input) {
    const PWM255 regulated = regulate(input);

    PWM255 pwm { 0 };
    if (input.mcu_overheated) {
        pwm = FanCooling::max_pwm;
    } else if (input.enclosure_active) {
        pwm = std::max(regulated, input.filtration_pwm);
    }

    return {
        .fan_pwm = cooling_.apply_pwm_overrides(input.fan_spinning, pwm),
        .alarm = alarm(),
    };
}

PWM255 XlChamberCooling::regulate(const Input &input) {
    if (!input.chamber_temp.has_value()) {
        return input.fan_target.value_or(PWM255 { 0 });
    }

    // Runs in every mode, so the overheating flags latch even with nothing to cool towards
    std::optional<Temperature> cooling_target;
    if (input.enclosure_active && mode(input.target) == Mode::cooling) {
        cooling_target = input.target;
    }
    return cooling_.compute_pwm_step(*input.chamber_temp, cooling_target, input.fan_target, max_auto_pwm);
}

XlChamberCooling::Alarm XlChamberCooling::alarm() const {
    if (cooling_.get_critical_temp_flag()) {
        return Alarm::critical;
    }
    if (cooling_.get_overheating_temp_flag()) {
        return Alarm::overheating;
    }
    return Alarm::none;
}

} // namespace buddy

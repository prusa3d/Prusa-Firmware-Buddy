#pragma once

#include "fan_cooling.hpp"

#include <cstdint>
#include <optional>
#include <pwm_utils.hpp>
#include <temperature.hpp>

namespace buddy {

/// Enclosure fan control of the XL chamber heated by the HT controller.
///
/// The chamber target selects how it is reached: a warm chamber by the heater, a cool one by the
/// enclosure fan, never both at once. The overheating protection of FanCooling runs in every mode.
/// The class does no I/O; the caller feeds the measurements and applies the outputs.
class XlChamberCooling final {
public:
    /// Chamber targets above this are reached by heating, targets at or below it by cooling
    static constexpr Temperature chamber_heating_threshold = 40.0f;

    /// Upper limit of the automatic cooling PWM
    static constexpr PWM255 max_auto_pwm = PWM255::from_percent(60);

    enum class Mode : uint8_t {
        none, ///< No target, neither heating nor cooling
        heating, ///< The heater regulates, the fan does not cool
        cooling, ///< The fan regulates, the heater is off
    };

    [[nodiscard]] static constexpr Mode mode(std::optional<Temperature> target) {
        if (!target.has_value()) {
            return Mode::none;
        }
        return *target > chamber_heating_threshold ? Mode::heating : Mode::cooling;
    }

    enum class Alarm : uint8_t {
        none,
        overheating, ///< Fan at full speed; the caller must keep the chamber heater off
        critical, ///< Fan at full speed; the caller must abort the print
    };

    struct Input {
        std::optional<Temperature> chamber_temp;
        std::optional<Temperature> target;
        PWM255OrAuto fan_target; ///< User request (M106 P3)
        PWM255 filtration_pwm; ///< Filtration output, a lower bound for the fan
        bool mcu_overheated; ///< Modular bed MCU needs the fan at full speed
        bool fan_spinning;
        bool enclosure_active; ///< Enclosure is enabled and its fan was detected
    };

    struct Output {
        PWM255 fan_pwm;
        Alarm alarm;
    };

    /// Call once every FanCooling::dt_s.
    /// Without a chamber temperature, a latched alarm persists and the fan keeps its overrides.
    [[nodiscard]] Output step(const Input &input);

private:
    /// Fan PWM asked by the regulator or the user, before the enclosure and safety gating
    [[nodiscard]] PWM255 regulate(const Input &input);
    [[nodiscard]] Alarm alarm() const;

    FanCooling cooling_;
};

} // namespace buddy

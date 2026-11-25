#pragma once

#include "hal_pwm.hpp"
#include <puppy_shared/gpio_pin.hpp>

#include <cstdint>
#include <stm32g0xx_hal.h>

namespace hal {

/// The heater output and the two interlock lines that gate it.
///
/// The board puts a latching over-current comparator in hardware, ahead of the control loop. Once it fires, the
/// whole 24 V rail dies -- heater AND both fans -- until the reset line is pulsed. That asymmetry is why the latch
/// lives here with the heater rather than as a free-standing object: nothing can drive the heater without also
/// understanding it.
///
/// SAFETY INVARIANT: the reset line is PULSED, never held. It is the latch's ~R input, so holding it low pins
/// ~D_FAULT deasserted and the comparator stops being able to cut the rail at all -- the hardware current limit is
/// gone for as long as the pin is low. clear_fault_latch() is the only code that pulls it low, it runs once from
/// start() and it is bounded by Config::fault_reset_pulse_ms. reassert() writes the line back to inactive every
/// control window, so a flipped bit in the port's output register lasts one window at most.
///
/// The rail enable has no software mirror. The pin is read back wherever the rail state is needed, so a stuck heater
/// is never judged on a copy that disagrees with the pin. The loop writes the enable every window in both directions.
class Heater final {
public:
    struct Config {
        uint32_t fault_reset_pulse_ms;
        uint32_t rail_settle_ms; ///< the capacitor bank is still charging this long after the rail comes up

        bool operator==(const Config &) const = default;
    };

    constexpr Heater(PwmOutput pwm, GPIOPin enable, GPIOPin fault_in, GPIOPin fault_reset, const Config &config)
        : pwm_(pwm)
        , enable_(enable)
        , fault_in_(fault_in)
        , fault_reset_(fault_reset)
        , config_(config) {}

    /// Brings the pins up parked and configures the PWM channel, without starting the timer: the timer's
    /// configuration is locked in hardware between configure() and start().
    void configure();

    /// Starts the PWM output and clears the fault latch. Pulses the latch reset with a blocking HAL_Delay().
    void start();

    void set_duty(uint16_t permille) { pwm_.set(permille); }
    [[nodiscard]] uint16_t get_duty() const { return pwm_.get(); }

    /// Half of the hardware AND that gates the rail. Off means heater and both fans dead at the connector.
    void set_enable(bool enable);
    [[nodiscard]] bool get_enable() const { return enable_.read(); }

    /// The rail has been up for rail_settle_ms, so the bank behind it has charged and the heater may load it. Signed
    /// on purpose: a rail-up time that lies in the future reads as not settled. set_enable() keeps the age bounded.
    [[nodiscard]] bool rail_settled(uint32_t now_ms) const {
        return enable_.read() && static_cast<int32_t>(now_ms - rail_up_ms_) >= static_cast<int32_t>(config_.rail_settle_ms);
    }

    /// Once per control window: writes the latch reset line back to its inactive level, see the class comment.
    void reassert();

    /// Live state of the latch. The latch holds in hardware until it is reset, so a level read cannot miss a trip.
    [[nodiscard]] bool hardware_fault() const { return fault_in_.read(); }
    /// Same channel, pins and configuration as @p other. The state is not compared.
    [[nodiscard]] constexpr bool same_bindings(const Heater &other) const {
        return pwm_.same_channel(other.pwm_) && enable_ == other.enable_ && fault_in_ == other.fault_in_
            && fault_reset_ == other.fault_reset_ && config_ == other.config_;
    }

private:
    // Pulse the reset line low to clear the latch. Walked through the NAND truth table rather than assumed: both
    // inputs idle high, the comparator pulling S low sets the fault and it HOLDS after the comparator recovers, and
    // only pulling R low clears it. Push-pull, because the node's pull-up would take ~10 ms to recover from Hi-Z
    // against ~10 us driven.
    void clear_fault_latch();

    PwmOutput pwm_;
    GPIOPin enable_;
    GPIOPin fault_in_;
    GPIOPin fault_reset_;
    Config config_;
    uint32_t rail_up_ms_ { 0 };
};

namespace heater {
    /// The heater's TIM1 channel. The register images of the hardware check are written for these values.
    inline constexpr uint32_t pwm_channel = TIM_CHANNEL_2;
    inline constexpr uint8_t pwm_af = GPIO_AF1_TIM1;
    inline constexpr uint32_t pwm_polarity = TIM_OCPOLARITY_HIGH;

    /// Heater PWM timer (peripherals::htim1). Call once before Heater::configure().
    void init_timer();
} // namespace heater

} // namespace hal

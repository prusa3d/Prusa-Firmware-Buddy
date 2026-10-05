#pragma once

#include "hal_gpio.hpp"
#include "hal_pwm.hpp"

#include <cstdint>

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
/// gone for as long as the pin is low. clear_fault_latch() is the only writer, it runs once from setup() and it is
/// bounded by Config::fault_reset_pulse_ms.
class Heater final {
public:
    struct Config {
        uint32_t fault_reset_pulse_ms;
        uint32_t rail_settle_ms; ///< the capacitor bank is still charging this long after the rail comes up
    };

    constexpr Heater(PwmOutput pwm, GPIOPin enable, GPIOPin fault_in, GPIOPin fault_reset, const Config &config)
        : pwm_(pwm)
        , enable_(enable)
        , fault_in_(fault_in)
        , fault_reset_(fault_reset)
        , config_(config) {}

    /// Pulses the latch reset with a blocking HAL_Delay(), so call it before the scheduler starts.
    void setup();

    void set_duty(uint16_t permille) { pwm_.set(permille); }
    [[nodiscard]] uint16_t get_duty() const { return pwm_.get(); }

    /// Half of the hardware AND that gates the rail. Off means heater and both fans dead at the connector.
    void set_enable(bool enable);
    [[nodiscard]] bool get_enable() const { return enabled_; }

    /// The rail has been up for rail_settle_ms, so the bank behind it has charged and the heater may load it.
    [[nodiscard]] bool rail_settled(uint32_t now_ms) const {
        return enabled_ && static_cast<uint32_t>(now_ms - rail_up_ms_) >= config_.rail_settle_ms;
    }

    /// Live state of the latch. The latch holds in hardware until it is reset, so a level read cannot miss a trip.
    [[nodiscard]] bool hardware_fault() const { return fault_in_.read(); }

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
    bool enabled_ { false };
    uint32_t rail_up_ms_ { 0 };
};

namespace heater {
    /// Heater PWM timer (peripherals::htim1). Call once before PwmOutput::setup() of the heater channel.
    void init_timer();
} // namespace heater

} // namespace hal

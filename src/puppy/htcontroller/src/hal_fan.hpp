#pragma once

#include "hal_gpio.hpp"
#include "hal_pwm.hpp"

#include <cstdint>

namespace hal {

/// One fan: a PWM channel and its own 24 V supply switch.
///
/// The supply switch is part of the fan rather than a separate object because the two are useless apart -- a fan
/// cannot turn without both, and every caller that wants one wants both. The tachometer of the reference design is
/// not ported yet, so a fan reports no speed.
class Fan final {
public:
    constexpr Fan(PwmOutput pwm, GPIOPin supply)
        : pwm_(pwm)
        , supply_(supply) {}

    void setup();

    /// Sets duty AND the supply together: zero duty powers the fan down, non-zero powers it up.
    void set_duty(uint16_t permille);
    [[nodiscard]] uint16_t get_duty() const { return pwm_.get(); }

private:
    PwmOutput pwm_;
    GPIOPin supply_;
};

namespace fan {
    /// Fan PWM timer (peripherals::htim3). Call once before PwmOutput::setup() of the fan channels.
    void init_timer();
} // namespace fan

} // namespace hal

#pragma once

#include "hal_pwm.hpp"
#include <puppy_shared/gpio_pin.hpp>

#include <control/tachometer.hpp>
#include <cstddef>
#include <cstdint>

namespace hal {

/// One fan: a PWM channel, its own 24 V supply switch and a tachometer.
///
/// The supply switch is part of the fan: a fan needs the PWM, the supply and the tachometer together.
class Fan final {
public:
    constexpr Fan(PwmOutput pwm, GPIOPin supply, Tachometer &tacho)
        : pwm_(pwm)
        , supply_(supply)
        , tacho_(tacho) {}

    void setup();

    /// Once per control window: folds the edges the capture ISR collected into rpm().
    void loop(uint32_t now_ms);

    /// Sets duty AND the supply together: zero duty powers the fan down, non-zero powers it up.
    void set_duty(uint16_t permille);
    [[nodiscard]] uint16_t get_duty() const { return pwm_.get(); }

    [[nodiscard]] uint32_t rpm() const { return tacho_.rpm(); }
    [[nodiscard]] const Tachometer &tachometer() const { return tacho_; }

private:
    PwmOutput pwm_;
    GPIOPin supply_;
    Tachometer &tacho_;
};

namespace fan {
    /// Fan PWM timer (peripherals::htim3). Call once before PwmOutput::setup() of the fan channels.
    void init_timer();

    /// Tachometer capture timer and pins, interrupt armed. Call once, after init_timer().
    void init_tachometer();

    /// The tachometer of the given fan, fed by the capture ISR.
    Tachometer &tachometer(size_t fan);

    /// True while every tachometer refers to its constant configuration
    [[nodiscard]] bool tachometers_bound();
} // namespace fan

} // namespace hal

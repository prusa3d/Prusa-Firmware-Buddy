#pragma once

#include <fanctl/CFanCtl3Wire.hpp>

/// CFanCtl3Wire with the PWM period shortened at higher duty.
/// The long period at low duty keeps the tacho measurable at low speed.
class CFanCtl3WireDynamic : public CFanCtl3Wire {
public:
    CFanCtl3WireDynamic(const CFanCtlPWM::WritePinFunc &write_pin_func, const CFanCtlTach::ReadPinFunc &read_pin_func, const FanParams &fan_params);

    bool set_pwm(uint16_t pwm) override;
    bool selftest_set_pwm(uint8_t pwm) override;

private:
    /// Clamps a non-zero PWM (0-255), sets the PWM period for it, and returns the PWM to scale.
    uint16_t apply_dynamic_period(uint16_t pwm);
};

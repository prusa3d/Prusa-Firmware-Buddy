#include <fanctl/CFanCtl3WireDynamic.hpp>

#include <algorithm>

CFanCtl3WireDynamic::CFanCtl3WireDynamic(const CFanCtlPWM::WritePinFunc &write_pin_func, const CFanCtlTach::ReadPinFunc &read_pin_func, const FanParams &fan_params)
    : CFanCtl3Wire(write_pin_func, read_pin_func, fan_params) {
    setPhaseShiftMode(CFanCtlPWM::PhaseShiftMode::none);
}

bool CFanCtl3WireDynamic::set_pwm(uint16_t pwm) {
    if (selftest_mode) {
        return false;
    }
    if (pwm) {
        pwm = std::clamp<uint16_t>(pwm, 255 * 9 / 100 /* 9% min */, 255);
        uint8_t val = 0;
        if (pwm < 50) {
            val = 250;
        } else if (pwm < 80) {
            val = 125;
        } else if (pwm < 120) {
            val = 50;
        } else {
            val = 40;
        }
        m_pwm.set_max_PWM(val);
        m_pwm.set_min_PWM(val / 10);
        m_pwm.set_PhaseShiftThr(val * 4 / 10);
    }
    m_PWMValue = scalePWM(pwm);
    return true;
}

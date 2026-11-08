#include <fanctl/CFanCtl3WireDynamic.hpp>
#include <fanctl/dynamic_pwm.hpp>

#include <algorithm>

CFanCtl3WireDynamic::CFanCtl3WireDynamic(const CFanCtlPWM::WritePinFunc &write_pin_func, const CFanCtlTach::ReadPinFunc &read_pin_func, const FanParams &fan_params)
    : CFanCtl3Wire(write_pin_func, read_pin_func, fan_params) {
    setPhaseShiftMode(CFanCtlPWM::PhaseShiftMode::none);
}

uint16_t CFanCtl3WireDynamic::apply_dynamic_period(uint16_t pwm) {
    if (pwm == 0) {
        return 0;
    }
    pwm = std::clamp<uint16_t>(pwm, 255 * 9 / 100 /* 9% min */, 255);
    const uint8_t period = fanctl::dynamic_pwm_period(static_cast<uint8_t>(pwm));
    m_pwm.set_max_PWM(period);
    m_pwm.set_min_PWM(period / 10);
    m_pwm.set_PhaseShiftThr(period * 4 / 10);
    return pwm;
}

bool CFanCtl3WireDynamic::set_pwm(uint16_t pwm) {
    if (selftest_mode) {
        return false;
    }
    m_PWMValue = scalePWM(apply_dynamic_period(pwm));
    return true;
}

// The self test must use the same PWM periods as a print. Otherwise it keeps the period of the
// last set_pwm() and does not test the slow periods that low print fan speeds use.
bool CFanCtl3WireDynamic::selftest_set_pwm(uint8_t pwm) {
    if (!selftest_mode) {
        return false;
    }
    m_PWMValue = scalePWM(apply_dynamic_period(pwm));
    return true;
}

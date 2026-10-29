#include "hal_heater.hpp"

#include "config.hpp"
#include "hal.hpp"

#include <device/peripherals.hpp>

namespace hal {

namespace peripherals {
    TIM_HandleTypeDef htim1;
} // namespace peripherals

void Heater::configure() {
    // Order matters: the enable goes out inactive first, so the rail cannot come up while the PWM pin is still
    // being configured.
    enable_.setup_output();
    fault_reset_.setup_output();
    fault_reset_.write(false); // inactive == idle high, see the pin's Active polarity
    fault_in_.setup_input();

    pwm_.configure();
}

void Heater::start() {
    pwm_.start();

    // Clear whatever the latch held from a previous run, then release. Doing it at boot rather than waiting for an
    // operator is deliberate: a board that comes up dead because it tripped yesterday is one someone concludes is
    // broken. Safe, because if the condition still holds the comparator re-arms immediately and the control loop
    // sees it next window.
    clear_fault_latch();
}

void Heater::set_enable(bool enable) {
    const uint32_t now_ms = HAL_GetTick();
    if (enable && !enable_.read()) {
        rail_up_ms_ = now_ms;
    } else if (enable) {
        // Keeps the age between one and two settle times. Otherwise the signed age wraps after 24.8 days of rail up,
        // and a flipped bit in the time lasts until the age wraps back. The second settle time is the margin for a
        // caller whose time is older than the tick: its settle check must not see a settled rail as fresh.
        const int32_t age_ms = static_cast<int32_t>(now_ms - rail_up_ms_);
        if (age_ms < 0) {
            rail_up_ms_ = now_ms;
        } else if (age_ms > 2 * static_cast<int32_t>(config_.rail_settle_ms)) {
            rail_up_ms_ = now_ms - 2 * config_.rail_settle_ms;
        }
    }
    enable_.write(enable);
}

void Heater::reassert() {
    fault_reset_.write(false);
}

// PULSED, never held. This is the latch's ~R input: holding it low pins ~D_FAULT deasserted and takes the hardware
// comparator out of the circuit entirely. Push-pull both ways, because the node's pull-up would take ~10 ms to
// recover from Hi-Z against ~10 us driven.
void Heater::clear_fault_latch() {
    fault_reset_.write(true);
    HAL_Delay(config_.fault_reset_pulse_ms);
    fault_reset_.write(false);
    HAL_Delay(config_.fault_reset_pulse_ms);
    rail_up_ms_ = HAL_GetTick(); // a latch that was holding the rail down has just let it back up
}

// TIM1 sits on APBENR2, not APBENR1 like every other timer here. MOE is not set here: HAL_TIM_PWM_Start() does it
// for break-capable instances, and PwmOutput calls that.
void heater::init_timer() {
    using namespace htcontroller::config;

    __HAL_RCC_TIM1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    TIM_HandleTypeDef &h = peripherals::htim1;
    h.Instance = TIM1;
    h.Init.Prescaler = heater_pwm_psc;
    h.Init.CounterMode = TIM_COUNTERMODE_UP;
    h.Init.Period = heater_pwm_arr;
    h.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    h.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    h.Init.RepetitionCounter = 0;
    check(HAL_TIM_PWM_Init(&h));
}

} // namespace hal

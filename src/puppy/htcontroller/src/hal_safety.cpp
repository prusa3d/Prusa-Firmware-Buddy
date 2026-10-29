/// @file
#include "hal_safety.hpp"

#include "config.hpp"
#include "hal.hpp"
#include "hal_heater.hpp"

#include <cinttypes>
#include <cstddef>
#include <device/peripherals.hpp>
#include <logging/log.hpp>
#include <safety/register_image.hpp>
#include <span>
#include <stm32g0xx_hal.h>

LOG_COMPONENT_REF(HTController);

// What the hardware can lock, what it cannot, and what this file does about each. The heater is TIM1 channel 2 on
// PB3, its rail enable PB1, the over-current latch's ~D_FAULT on PA8 and the latch reset ~D_RS_RESET on PA10.
//
// LOCKED IN HARDWARE, until the next reset:
//  - TIM1 BDTR LOCK level 3 freezes the output polarity (CCER CC2P), the output mode and preload (CCMR1 OC2M,
//    OC2PE), the idle level (CR2 OIS2), the break configuration (BKE, BKP, AOE, OSSI, OSSR), the break input
//    selection (AF1) and the dead time. An inverted polarity would turn duty 0 into 100 %.
//  - GPIO LCKR freezes the mode, type, speed, pull and alternate function of PB1, PB3, PA8 and PA10.
//  - SYSCFG CFGR2 routes a core lockup and a flash ECC error into the TIM1 break input and locks that routing. A
//    break clears MOE and drives the heater pin to its idle level (low, OSSI with OIS2 = 0) before any software
//    runs. The NMI handler, or the watchdog after a lockup, then resets the board.
// A lock stops a write, not a bit that flips in the register itself. So the locked fields are verified every
// millisecond too, with the registers below.
//
// NOT LOCKABLE, so verified every millisecond as the condition of the watchdog kick (heater_hardware_configured):
//  - TIM1 CR1 (a stopped, one-pulse, update-disabled or center-aligned counter freezes or distorts the output), SMCR
//    (a slave mode can stop the counter), RCR (delays every duty update), ARR and PSC (the duty scale),
//  - the timer's clock enable in RCC, without the clock the output keeps its last level,
//  - the ~D_RS_RESET output level, low holds the hardware comparator out of the circuit,
//  - the lock bits themselves, so that a lock that got lost is noticed.
// A failed check is not repaired from an image in RAM, which could be corrupted too: the kicks stop and the IWDG
// resets the board within its period, while the hardware comparator still covers the heater.
// The ~D_RS_RESET level is the exception: the control loop writes it back every window, so a flip there only
// withholds the kicks for one window.
//
// NOT CHECKED: CCR2 (rewritten every window by the control loop), the output level of the enable pin (an intent
// the control loop writes every window).
namespace hal::safety {

namespace {

    using ::safety::RegisterImage;
    using namespace htcontroller::config;

    constexpr uintptr_t tim1(size_t offset) { return TIM1_BASE + offset; }
    constexpr uintptr_t gpioa(size_t offset) { return GPIOA_BASE + offset; }
    constexpr uintptr_t gpiob(size_t offset) { return GPIOB_BASE + offset; }
    constexpr uintptr_t syscfg(size_t offset) { return SYSCFG_BASE + offset; }
    constexpr uintptr_t rcc(size_t offset) { return RCC_BASE + offset; }

    // GPIO bit fields by pin mask: MODER two bits per pin, OTYPER one, AFRL four (pins 0-7 only)
    constexpr uint32_t pin_index(uint16_t pin) {
        uint32_t index = 0;
        while ((static_cast<uint32_t>(pin) >> index) != 1u) {
            ++index;
        }
        return index;
    }
    constexpr uint32_t moder_mask(uint16_t pin) { return 0x3u << (2 * pin_index(pin)); }
    constexpr uint32_t moder_value(uint16_t pin, uint32_t mode) { return mode << (2 * pin_index(pin)); }
    template <uint16_t pin>
    constexpr uint32_t afrl_mask() {
        static_assert(pin_index(pin) < 8, "AFRL holds pins 0-7, AFRH the others");
        return 0xFu << (4 * pin_index(pin));
    }
    template <uint16_t pin>
    constexpr uint32_t afrl_value(uint32_t af) {
        static_assert(pin_index(pin) < 8, "AFRL holds pins 0-7, AFRH the others");
        return af << (4 * pin_index(pin));
    }
    constexpr uint32_t mode_input = 0b00;
    constexpr uint32_t mode_output = 0b01;
    constexpr uint32_t mode_alternate = 0b10;

    // The pins of each port that are locked. Each port's lock sequence can be run once per reset, so all pins of a
    // port go in one call.
    constexpr uint16_t gpiob_locked_pins = D_ENABLE_Pin | D_HEATER_PWM_Pin;
    constexpr uint16_t gpioa_locked_pins = D_FAULT_Pin | D_RS_RESET_Pin;

    // The one BDTR write, and the first one after reset. The LOCK bits freeze at the first write, so everything goes
    // in this single write and nothing may write the register before it. The main output enable (MOE) is not locked,
    // the PWM start sets it later.
    //  - OSSI: the idle level is driven, not high-impedance, so a break drives the heater pin low.
    //  - BKE, BKP: the break input is enabled for the system sources, active high. The sources are fixed active high
    //    and BKP is the polarity of their combination. Active low holds the break asserted while no source fires
    //    (MEASURED on beta1, 2026-10-30).
    //  - No automatic re-enable after a break. Lock level 3.
    constexpr uint32_t bdtr_value = TIM_BDTR_OSSI | TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_LOCK;
    constexpr uint32_t bdtr_locked_fields = TIM_BDTR_LOCK | TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_AOE | TIM_BDTR_OSSI
        | TIM_BDTR_OSSR | TIM_BDTR_DTG | TIM_BDTR_BKF;
    constexpr uint32_t ccmr1_pwm1_preloaded = TIM_CCMR1_OC2M_2 | TIM_CCMR1_OC2M_1 | TIM_CCMR1_OC2PE;
    // The SRAM parity error is not routed: the parity check is off in this board's option bytes
    constexpr uint32_t syscfg_break_sources = SYSCFG_CFGR2_CLL | SYSCFG_CFGR2_ECCL;

    static_assert(heater::pwm_channel == TIM_CHANNEL_2, "the TIM1 images below are written for channel 2");
    static_assert(heater::pwm_polarity == TIM_OCPOLARITY_HIGH, "the TIM1 CCER image below expects CC2P clear");

    // Every field a lock covers, and the routing
    constexpr RegisterImage locked_images[] = {
        { tim1(offsetof(TIM_TypeDef, BDTR)), bdtr_locked_fields | TIM_BDTR_MOE, bdtr_value | TIM_BDTR_MOE, "TIM1 BDTR" },
        { tim1(offsetof(TIM_TypeDef, CCER)), TIM_CCER_CC2E | TIM_CCER_CC2P | TIM_CCER_CC2NE | TIM_CCER_CC2NP, TIM_CCER_CC2E, "TIM1 CCER" },
        { tim1(offsetof(TIM_TypeDef, CCMR1)), TIM_CCMR1_OC2M | TIM_CCMR1_OC2PE | TIM_CCMR1_CC2S, ccmr1_pwm1_preloaded, "TIM1 CCMR1" },
        { tim1(offsetof(TIM_TypeDef, CR2)), TIM_CR2_OIS2 | TIM_CR2_OIS2N, 0, "TIM1 CR2" },
        { tim1(offsetof(TIM_TypeDef, AF1)), TIM1_AF1_BKINE, 0, "TIM1 AF1" },
        { syscfg(offsetof(SYSCFG_TypeDef, CFGR2)), syscfg_break_sources, syscfg_break_sources, "SYSCFG CFGR2" },
        { gpiob(offsetof(GPIO_TypeDef, LCKR)), GPIO_LCKR_LCKK | gpiob_locked_pins, GPIO_LCKR_LCKK | gpiob_locked_pins, "GPIOB LCKR" },
        { gpioa(offsetof(GPIO_TypeDef, LCKR)), GPIO_LCKR_LCKK | gpioa_locked_pins, GPIO_LCKR_LCKK | gpioa_locked_pins, "GPIOA LCKR" },
        { gpiob(offsetof(GPIO_TypeDef, MODER)), moder_mask(D_ENABLE_Pin) | moder_mask(D_HEATER_PWM_Pin),
            moder_value(D_ENABLE_Pin, mode_output) | moder_value(D_HEATER_PWM_Pin, mode_alternate), "GPIOB MODER" },
        { gpiob(offsetof(GPIO_TypeDef, OTYPER)), gpiob_locked_pins, 0, "GPIOB OTYPER" },
        { gpiob(offsetof(GPIO_TypeDef, AFR[0])), afrl_mask<D_HEATER_PWM_Pin>(), afrl_value<D_HEATER_PWM_Pin>(heater::pwm_af), "GPIOB AFRL" },
        { gpioa(offsetof(GPIO_TypeDef, MODER)), moder_mask(D_FAULT_Pin) | moder_mask(D_RS_RESET_Pin),
            moder_value(D_FAULT_Pin, mode_input) | moder_value(D_RS_RESET_Pin, mode_output), "GPIOA MODER" },
        { gpioa(offsetof(GPIO_TypeDef, OTYPER)), D_RS_RESET_Pin, 0, "GPIOA OTYPER" },
    };

    // What no lock covers and could switch the heater on or keep it on, plus the locks
    constexpr RegisterImage running_images[] = {
        { rcc(offsetof(RCC_TypeDef, APBENR2)), RCC_APBENR2_TIM1EN, RCC_APBENR2_TIM1EN, "RCC TIM1 clock" },
        { tim1(offsetof(TIM_TypeDef, CR1)), TIM_CR1_CEN | TIM_CR1_DIR | TIM_CR1_CMS | TIM_CR1_UDIS | TIM_CR1_OPM, TIM_CR1_CEN, "TIM1 CR1" },
        { tim1(offsetof(TIM_TypeDef, SMCR)), TIM_SMCR_SMS, 0, "TIM1 SMCR" },
        { tim1(offsetof(TIM_TypeDef, RCR)), TIM_RCR_REP, 0, "TIM1 RCR" },
        { tim1(offsetof(TIM_TypeDef, ARR)), 0xFFFF, heater_pwm_arr, "TIM1 ARR" },
        { tim1(offsetof(TIM_TypeDef, PSC)), 0xFFFF, heater_pwm_psc, "TIM1 PSC" },
        { tim1(offsetof(TIM_TypeDef, BDTR)), TIM_BDTR_LOCK, TIM_BDTR_LOCK, "TIM1 BDTR lock" },
        { gpioa(offsetof(GPIO_TypeDef, ODR)), D_RS_RESET_Pin, D_RS_RESET_Pin, "~D_RS_RESET inactive" },
        { gpioa(offsetof(GPIO_TypeDef, LCKR)), GPIO_LCKR_LCKK, GPIO_LCKR_LCKK, "GPIOA lock" },
        { gpiob(offsetof(GPIO_TypeDef, LCKR)), GPIO_LCKR_LCKK, GPIO_LCKR_LCKK, "GPIOB lock" },
    };

    const RegisterImage *first_heater_mismatch() {
        if (const RegisterImage *mismatch = ::safety::first_mismatch(running_images); mismatch != nullptr) {
            return mismatch;
        }
        return ::safety::first_mismatch(locked_images);
    }

    void log_mismatch(const RegisterImage &mismatch, const char *consequence) {
        log_error(HTController, "Heater hardware: %s reads 0x%08" PRIx32 ", expected 0x%08" PRIx32 " under mask 0x%08" PRIx32 ", %s",
            mismatch.name, mismatch.read(), mismatch.expected, mismatch.mask, consequence);
    }

    void verify_or_reset(std::span<const RegisterImage> images) {
        const RegisterImage *mismatch = ::safety::first_mismatch(images);
        if (mismatch == nullptr) {
            return;
        }
        log_mismatch(*mismatch, "resetting");
        HAL_Delay(10); // let the log line out
        hal::reset();
    }

} // namespace

void lock_heater_timer() {
    // The break input source before the lock: the BKIN pin is not wired on this board, so only the system sources
    // may break the timer. Then the routing, then the single BDTR write.
    CLEAR_BIT(TIM1->AF1, TIM1_AF1_BKINE);
    __HAL_SYSCFG_BREAK_LOCKUP_LOCK();
    __HAL_SYSCFG_BREAK_ECC_LOCK();
    TIM1->BDTR = bdtr_value;
}

void lock_heater_hardware() {
    HAL_GPIO_LockPin(GPIOB, gpiob_locked_pins);
    HAL_GPIO_LockPin(GPIOA, gpioa_locked_pins);

    verify_or_reset(locked_images);
    verify_or_reset(running_images);
    log_info(HTController, "Heater hardware locked: TIM1 BDTR 0x%08" PRIx32 ", GPIOA LCKR 0x%08" PRIx32 ", GPIOB LCKR 0x%08" PRIx32,
        TIM1->BDTR, GPIOA->LCKR, GPIOB->LCKR);
}

bool heater_hardware_configured() {
    return first_heater_mismatch() == nullptr;
}

void log_heater_hardware_mismatch() {
    if (const RegisterImage *mismatch = first_heater_mismatch(); mismatch != nullptr) {
        log_mismatch(*mismatch, "the watchdog kick is withheld");
    }
}

} // namespace hal::safety

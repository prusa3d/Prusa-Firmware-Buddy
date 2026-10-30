#include "hal_watchdog.hpp"

#include "config.hpp"

#include <bsod.h>
#include <stm32g0xx_hal.h>

namespace hal::watchdog {

static_assert(htcontroller::config::iwdg_prescaler == IWDG_PRESCALER_32, "the config's prescaler is the HAL's /32");

void init() {
    using namespace htcontroller::config;

    __HAL_RCC_DBGMCU_CLK_ENABLE();
    __HAL_DBGMCU_FREEZE_IWDG();

    IWDG_HandleTypeDef hiwdg {};
    hiwdg.Instance = IWDG;
    hiwdg.Init.Prescaler = iwdg_prescaler;
    hiwdg.Init.Reload = iwdg_reload;
    hiwdg.Init.Window = IWDG_WINDOW_DISABLE;
    if (HAL_IWDG_Init(&hiwdg) != HAL_OK) {
        bsod_system();
    }
}

void kick() {
    WRITE_REG(IWDG->KR, IWDG_KEY_RELOAD);
}

} // namespace hal::watchdog

#include "config.hpp"
#include "control_task.hpp"
#include "hal.hpp"
#include "hal_safety.hpp"
#include "hal_watchdog.hpp"
#include "logging.hpp"
#include "modbus.hpp"
#include "timing.h"

#include <cinttypes>
#include <cstddef>
#include <cstdlib>

#include <FreeRTOS.h>
#include <task.h>
#include <freertos/timing.hpp>
#include <bsod/bsod.h>
#include <logging/log.hpp>
#include <puppy_shared/watchdog.hpp>

// The debug lines (init steps, bus counters, first request) are silent at this severity: raise it to debug and
// build the debug preset to see them.
LOG_COMPONENT_DEF(HTController, logging::Severity::info);

// This magical incantation is required for fw_descriptor integration in cmake to work.
[[maybe_unused]] __attribute__((section(".fw_descriptor"), used)) const std::byte fw_descriptor[48] {};

namespace {

/// xlBuddy polls us continuously once we are up and only pulses our reset line
/// during its own bootstrap. When the bus goes quiet (xlBuddy rebooted, cable
/// unplugged) we reset ourselves back into the bootloader, where the heater
/// stays off, instead of running unsupervised.
constexpr uint32_t bus_silence_reset_ms = 30'000;

void check_bus_silence() {
    if (ticks_diff(ticks_ms(), htcontroller::modbus_task::last_request_ms()) > static_cast<int32_t>(bus_silence_reset_ms)) {
        log_error(HTController, "No Modbus request for %" PRIu32 " ms, resetting", bus_silence_reset_ms);
        freertos::delay(10); // let the log line out
        hal::reset();
    }
}

void main_task_code(void *) {
    FOREVER_WITH_WATCHDOG(htcontroller::config::watchdog_budget_main_ms) {
        freertos::delay(1000);
        check_bus_silence();
        [[maybe_unused]] const auto bus = htcontroller::modbus_task::stats();
        log_debug(HTController, "Alive: bus frames %" PRIu32 ", answered %" PRIu32 ", last answer %" PRId32 " ms ago, heater hardware %s",
            bus.frames_received, bus.responses_sent, ticks_diff(ticks_ms(), htcontroller::modbus_task::last_request_ms()),
            hal::safety::heater_hardware_configured() ? "holds" : "MISMATCH");
    }
}

/// The bootloader leaves the reset flags alone, so the end of the previous run is readable here. A watchdog reset
/// means the kicks stopped (a stalled task, or a heater register that stopped holding). A software reset is one of
/// our own fail-safe paths, which log their reason before resetting.
void log_reset_cause() {
    const uint32_t csr = RCC->CSR;
    log_info(HTController, "Starting, reset cause 0x%08" PRIx32 ":%s%s%s%s%s%s%s", csr,
        __HAL_RCC_GET_FLAG(RCC_FLAG_PINRST) ? " PIN" : "", __HAL_RCC_GET_FLAG(RCC_FLAG_PWRRST) ? " BOR" : "",
        __HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST) ? " SOFTWARE" : "", __HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) ? " IWDG" : "",
        __HAL_RCC_GET_FLAG(RCC_FLAG_WWDGRST) ? " WWDG" : "", __HAL_RCC_GET_FLAG(RCC_FLAG_LPWRRST) ? " LOW_POWER" : "",
        __HAL_RCC_GET_FLAG(RCC_FLAG_OBLRST) ? " OPTION_BYTES" : "");
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST)) {
        log_error(HTController, "Started after a watchdog reset");
    }
    __HAL_RCC_CLEAR_RESET_FLAGS();
}

constexpr size_t main_task_stack_size = 2048 / sizeof(StackType_t);
alignas(32) StackType_t main_task_stack[main_task_stack_size];
StaticTask_t main_task_control_block;

constexpr size_t modbus_task_stack_size = 1024 / sizeof(StackType_t);
alignas(32) StackType_t modbus_task_stack[modbus_task_stack_size];
StaticTask_t modbus_task_control_block;

constexpr size_t control_task_stack_size = htcontroller::config::control_task_stack_words;
alignas(32) StackType_t control_task_stack[control_task_stack_size];
StaticTask_t control_task_control_block;

} // namespace

extern "C" int main() {
    hal::init();
    htcontroller::logging_init();
    log_reset_cause();
    hal::watchdog::init();

    // The heating loop runs above the Modbus task: it is the one that keeps the heater safe
    [[maybe_unused]] TaskHandle_t control_task_handle = xTaskCreateStatic(
        [](void *) { htcontroller::control_task::run(); },
        "control_task",
        control_task_stack_size,
        nullptr,
        tskIDLE_PRIORITY + 3,
        control_task_stack,
        &control_task_control_block);

    [[maybe_unused]] TaskHandle_t modbus_task_handle = xTaskCreateStatic(
        [](void *) { htcontroller::modbus_task::run(); },
        "modbus_task",
        modbus_task_stack_size,
        nullptr,
        tskIDLE_PRIORITY + 2,
        modbus_task_stack,
        &modbus_task_control_block);

    [[maybe_unused]] TaskHandle_t main_task_handle = xTaskCreateStatic(
        main_task_code,
        "main_task",
        main_task_stack_size,
        nullptr,
        tskIDLE_PRIORITY + 1,
        main_task_stack,
        &main_task_control_block);

    // Start FreeRTOS scheduler and we are done.
    vTaskStartScheduler();
}

// The watchdog budgets in config.hpp are FreeRTOS ticks and read as milliseconds only at this rate
static_assert(configTICK_RATE_HZ == 1000);

// FreeRTOS SysTick hook: the one place the watchdog is kicked, on behalf of every task that has reported in time
// and only while the heater hardware holds its configuration (hal_safety.cpp says why a mismatch is not repaired).
// Until the control task has configured and locked the hardware, a few milliseconds after the scheduler starts, the
// check fails and the kicks are withheld. That gap is far shorter than the watchdog period.
extern "C" void vApplicationTickHook() {
    if (hal::safety::heater_hardware_configured()) {
        watchdog::manager().tick();
    }
}

extern "C" void vApplicationStackOverflowHook([[maybe_unused]] TaskHandle_t xTask, [[maybe_unused]] char *pcTaskName) {
    std::abort();
}

[[noreturn]] [[gnu::format(printf, 1, 4)]] void _bsod([[maybe_unused]] const char *fmt, [[maybe_unused]] const char *file_name, [[maybe_unused]] int line_number, ...) {
    hal::panic();
}

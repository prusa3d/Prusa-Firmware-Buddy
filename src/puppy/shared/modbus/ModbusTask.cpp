#include "ModbusTask.hpp"
#include "cmsis_os.h"
#include "device/hal.h"
#include <span>
#include <hal/HAL_MultiWatchdog.hpp>
#include <modbus/puppy_rs485.hpp>
#include "buddy/priorities_config.h"

namespace modbus::ModbusTask {

#define MODBUS_WATCHDOG_CHECK_PERIOD 500

extern "C" {
void ModbusTaskFunction(const void *argument);
}

static void ResetModbusWatchdog();
static void CheckModbusWatchdog();

static bool s_ModbusWatchdogActive = false;
static uint32_t s_ModbusWatchdogStartTime = 0;

static osThreadId s_OSThredHandle = nullptr;
osThreadDef(ModbusTask, ModbusTaskFunction, TASK_PRIORITY_MODBUS, 1, (256 * 4));

static bool s_ModbusEnabled = false;
static bool s_ExitThread = false;

static ModbusBuffer s_RX_Buffer;
static ModbusBuffer m_TX_Buffer;
static_assert(RS485_BUFFER_SIZE == ::modbus::puppy_rs485::max_frame_size);

bool Init() {
    s_OSThredHandle = osThreadCreate(osThread(ModbusTask), NULL);
    if (s_OSThredHandle == nullptr) {
        return false;
    }

    return true;
}

void EnableModbus() {
    s_ModbusEnabled = true;
}

void DisableModbus() {
    s_ModbusEnabled = false;
}

void ModbusTaskFunction([[maybe_unused]] const void *argument) {
    hal::MultiWatchdog wdg; // Add one instance of watchdog

    while (s_ExitThread == false) {
        const WritableBytes frame = ::modbus::puppy_rs485::receive(MODBUS_WATCHDOG_CHECK_PERIOD);
        if (!frame.empty()) {
            if (s_ModbusEnabled) {
                s_RX_Buffer.CopyData(reinterpret_cast<const uint8_t *>(frame.data()), frame.size());
                if (modbus::ModbusProtocol::ProcessFrame(&s_RX_Buffer, &m_TX_Buffer)) {
                    // Only an answer that went out counts as contact with xlBuddy
                    if (::modbus::puppy_rs485::transmit(std::as_bytes(std::span { &m_TX_Buffer[0], m_TX_Buffer.GetActualSize() }))) {
                        ResetModbusWatchdog();
                    }
                }
            }

            s_RX_Buffer.Reset();
        }

        wdg.kick(); // Reload this instance of watchdog
        CheckModbusWatchdog();
    }
}

void ResetModbusWatchdog() {
    s_ModbusWatchdogActive = true;
    s_ModbusWatchdogStartTime = osKernelSysTick();
}

void CheckModbusWatchdog() {
    uint32_t now = osKernelSysTick();

    if (s_ModbusWatchdogActive) {
        if (((int32_t)(now - s_ModbusWatchdogStartTime)) > MODBUS_WATCHDOG_TIMEOUT) {
            HAL_NVIC_SystemReset();
        }
    }
}

} // namespace modbus::ModbusTask

#include "ModbusInit.hpp"
#include "hal/HAL_RS485.hpp"
#include "ModbusRegisters.hpp"
#include "ModbusProtocol.hpp"
#include "ModbusTask.hpp"
#include "PuppyConfig.hpp"
#include "ModbusControl.hpp"
#include <fifo_coder/fifo_encoder.hpp>
#include "startup/ApplicationStartupArguments.hpp"
#include <bsod/bsod.h>

namespace dwarf {

void modbus_init() {
    hal::init_rs485();

    ModbusRegisters::Init();

    modbus::ModbusProtocol::Init(get_assigned_modbus_address());

    bool ret = ModbusControl::Init();
    debug_assert(ret);

    ret = modbus::ModbusTask::Init();
    debug_assert(ret);
}

} // namespace dwarf

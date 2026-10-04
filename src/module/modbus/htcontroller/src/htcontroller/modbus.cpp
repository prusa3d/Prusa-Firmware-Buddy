/// @file
#include <htcontroller/modbus.hpp>

#include <modbus/traits.hpp>

static_assert(modbus::RegisterFile<htcontroller::modbus::Status>);
static_assert(modbus::RegisterFile<htcontroller::modbus::Control>);

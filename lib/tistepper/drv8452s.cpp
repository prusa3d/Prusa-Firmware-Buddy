#include "drv8452s.hpp"
#include <common/visit_all_struct_fields.hpp>

namespace driver::tistepper {

void Drv8452s::init() {
    ArduinoSpiInterface::init();

    visit_all_struct_fields(regs, [&](auto &reg) {
        typedef typename std::remove_reference<decltype(reg)>::type reg_t;
        if constexpr (reg_t::mode != detail::RegisterMode::Write) {
            read(reg);
        }
    });
}

void Drv8452s::push() {
    visit_all_struct_fields(regs, [&](auto &reg) {
        typedef typename std::remove_reference<decltype(reg)>::type reg_t;
        if constexpr (reg_t::mode != detail::RegisterMode::Read) {
            write(reg);
        }
    });
}

void Drv8452s::reportAllRegisters(stdext::inplace_function<report_func_t> callback) const {
    visit_all_struct_fields(regs, [&](auto &reg) {
        callback(reg, reg.addr, reg.mode);
    });
}

} // namespace driver::tistepper

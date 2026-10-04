#include "modbus.hpp"

#include "hal.hpp"
#include "timing.h"

#include <FreeRTOS.h>
#include <task.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <htcontroller/modbus.hpp>
#include <modbus/modbus.hpp>
#include <modbus/register_file.hpp>

namespace htcontroller::modbus_task {

namespace {

    using StatusRegs = ::htcontroller::modbus::Status;
    using ControlRegs = ::htcontroller::modbus::Control;
    using Status = ::modbus::Callbacks::Status;

    std::atomic<uint32_t> last_request_ms_value { 0 };

    // Shared between the Modbus task (writer) and the heater control (reader).
    // Wider than a word, so guarded by a critical section instead of being atomic.
    ControlCommand last_control_value {};
    bool last_control_valid = false;

    void fill_status(StatusRegs &status) {
        // Transport only for now: the sensing and the heater loop are not implemented
        // yet, so everything that will come from them is reported as unavailable / idle.
        status = StatusRegs {
            .node_state = ::htcontroller::modbus::node_state_operational,
            .uptime_s = static_cast<uint16_t>(ticks_ms() / 1000),
            .fault_flags = 0,
            .chamber_temp_dc = ::htcontroller::modbus::temperature_invalid,
            .outlet_temp_dc = ::htcontroller::modbus::temperature_invalid,
            .ribs_temp_dc = ::htcontroller::modbus::temperature_invalid,
            .fan_rpm = {},
            .heater_pwm = 0,
            // The control loop will accumulate duty * dt between two reads; this read
            // then reports the average and restarts the accumulation.
            .heater_avg_power = 0,
        };
    }

    Status apply_control(const ControlRegs &control) {
        constexpr uint16_t pwm_max = 255;
        constexpr uint16_t temperature_invalid = ::htcontroller::modbus::temperature_invalid;
        const bool pwm_ok = control.heater_pwm_max <= pwm_max && std::ranges::all_of(control.fan_pwm, [](uint16_t pwm) { return pwm <= pwm_max || pwm == ::htcontroller::modbus::fan_pwm_auto; });
        const bool targets_ok = control.chamber_target_temp != temperature_invalid && control.bed_target_temp != temperature_invalid;
        if (!pwm_ok || !targets_ok) {
            return Status::IllegalValue;
        }

        const ControlCommand command { .control = control, .received_ms = ticks_ms() };
        taskENTER_CRITICAL();
        last_control_value = command;
        last_control_valid = true;
        taskEXIT_CRITICAL();
        return Status::Ok;
    }

    struct Logic final : public ::modbus::Callbacks {
        [[nodiscard]] ::modbus::ServerAddress server_address() const final {
            return ::modbus::ServerAddress::htcontroller;
        }

        Status read_registers(const uint16_t address, std::span<uint16_t> out) final {
            return ::modbus::read_register_file<StatusRegs>(address, out, [](auto &file) { fill_status(file); });
        }

        Status write_registers(const uint16_t address, std::span<const uint16_t> in) final {
            return ::modbus::write_register_file<ControlRegs>(address, in, [](const auto &file) { return apply_control(file); });
        }
    };

} // namespace

uint32_t last_request_ms() {
    return last_request_ms_value.load();
}

std::optional<ControlCommand> last_control() {
    taskENTER_CRITICAL();
    const bool valid = last_control_valid;
    const ControlCommand command = last_control_value;
    taskEXIT_CRITICAL();
    if (!valid) {
        return std::nullopt;
    }
    return command;
}

void run() {
    Logic logic;
    auto handlers = std::to_array<::modbus::Callbacks *>({ &logic });
    ::modbus::Dispatch dispatch(std::span { handlers });
    alignas(uint16_t) static std::array<std::byte, 256> response_buffer;

    // Armed before the first poll, so a master that never talks to us still trips the silence reset
    last_request_ms_value.store(ticks_ms());

    WritableBytes response;
    for (;;) {
        const auto request = hal::rs485::maybe_transmit_and_then_receive(response);
        response = ::modbus::handle_transaction(dispatch, request, response_buffer);
        if (!response.empty()) {
            // A response means a valid request for our address
            last_request_ms_value.store(ticks_ms());
        }
    }
}

} // namespace htcontroller::modbus_task

#include "modbus.hpp"

#include "config.hpp"
#include "control_task.hpp"
#include "hal.hpp"
#include "timing.h"

#include <FreeRTOS.h>
#include <task.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <optional>
#include <htcontroller/modbus.hpp>
#include <logging/log.hpp>
#include <modbus/modbus.hpp>
#include <modbus/register_file.hpp>
#include <modbus/puppy_rs485.hpp>
#include <puppy_shared/watchdog.hpp>

LOG_COMPONENT_REF(HTController);

namespace htcontroller::modbus_task {

namespace {

    using StatusRegs = ::htcontroller::modbus::Status;
    using ControlRegs = ::htcontroller::modbus::Control;
    using Status = ::modbus::Callbacks::Status;

    std::atomic<uint32_t> last_answer_ms_value { 0 };
    // Written by the Modbus task only, read by the alive log line
    std::atomic<uint32_t> requests_received_value { 0 };
    std::atomic<uint32_t> responses_sent_value { 0 };

    // Shared between the Modbus task (writer) and the heater control (reader).
    // Wider than a word, so guarded by a critical section instead of being atomic.
    ControlRegs last_control_value {};
    bool last_control_valid = false;

    uint16_t to_decidegree(std::optional<int32_t> milli_c) {
        if (!milli_c || *milli_c < 0) {
            return ::htcontroller::modbus::temperature_invalid;
        }
        return static_cast<uint16_t>(std::min<int32_t>(*milli_c / config::milli_c_per_decidegree, ::htcontroller::modbus::temperature_max));
    }

    void fill_status(StatusRegs &status) {
        const auto snapshot = control_task::take_snapshot();
        status = StatusRegs {
            .node_state = snapshot.operational ? ::htcontroller::modbus::node_state_operational : ::htcontroller::modbus::node_state_initializing,
            .uptime_s = static_cast<uint16_t>(ticks_ms() / 1000),
            .fault_flags = snapshot.fault_flags,
            .chamber_temp_dc = to_decidegree(snapshot.temps_milli_c[0]),
            .chamber_temp_corrected_dc = to_decidegree(snapshot.chamber_milli_c),
            .outlet_temp_dc = to_decidegree(snapshot.temps_milli_c[1]),
            .ribs_temp_dc = to_decidegree(snapshot.temps_milli_c[2]),
            .fan_rpm = snapshot.fan_rpm,
            .fan_pwm = { config::permille_to_pwm(snapshot.fan_permille[0]), config::permille_to_pwm(snapshot.fan_permille[1]) },
            .heater_pwm = config::permille_to_pwm(snapshot.applied_permille),
            // Average duty since the previous read; the read restarts the accumulation
            .heater_avg_power = static_cast<uint16_t>(snapshot.duty_windows ? snapshot.duty_sum_permille / snapshot.duty_windows : 0),
            // Peak since the previous read; the read restarts it
            .heater_peak_current = static_cast<uint16_t>(std::clamp<int32_t>(snapshot.heater_peak_ma, 0, UINT16_MAX)),
            .heater_avg_current = static_cast<uint16_t>(std::clamp<int64_t>(snapshot.duty_windows ? snapshot.heater_ma_sum / snapshot.duty_windows : 0, 0, UINT16_MAX)),
        };
    }

    Status apply_control(const ControlRegs &control) {
        constexpr uint16_t temperature_invalid = ::htcontroller::modbus::temperature_invalid;
        const bool pwm_ok = control.heater_pwm_max <= config::modbus_pwm_max
            && std::ranges::all_of(control.fan_pwm, [](uint16_t pwm) { return pwm <= config::modbus_pwm_max || pwm == ::htcontroller::modbus::fan_pwm_auto; });
        const bool targets_ok = control.chamber_target_temp != temperature_invalid && control.bed_target_temp != temperature_invalid;
        if (!pwm_ok || !targets_ok
            || control.chamber_target_temp > ::htcontroller::modbus::chamber_target_temp_max) {
            return Status::IllegalValue;
        }

        taskENTER_CRITICAL();
        last_control_value = control;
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

uint32_t last_answer_ms() {
    return last_answer_ms_value.load();
}

Stats stats() {
    return { requests_received_value.load(), responses_sent_value.load() };
}

std::optional<ControlRegs> last_control() {
    taskENTER_CRITICAL();
    const bool valid = last_control_valid;
    const ControlRegs command = last_control_value;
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
    alignas(uint16_t) static std::array<std::byte, ::modbus::puppy_rs485::max_frame_size> response_buffer;

    // Armed before the first poll, so a master that never talks to us still trips the silence reset
    last_answer_ms_value.store(ticks_ms());
    log_debug(HTController, "Modbus task listening at address %u", static_cast<unsigned>(logic.server_address()));

    FOREVER_WITH_WATCHDOG(config::watchdog_budget_modbus_ms) {
        const auto request = ::modbus::puppy_rs485::receive(config::rs485_receive_timeout_ms);
        if (request.empty()) {
            continue;
        }
        requests_received_value.store(requests_received_value.load() + 1);
        const auto response = ::modbus::handle_transaction(dispatch, request, response_buffer);
        if (response.empty()) {
            continue;
        }
        // Only an answer that went out counts as contact with xlBuddy
        if (!::modbus::puppy_rs485::transmit(response)) {
            continue;
        }
        last_answer_ms_value.store(ticks_ms());
        if (responses_sent_value.load() == 0) {
            log_debug(HTController, "First request answered: function %u", static_cast<unsigned>(response[1]));
        }
        responses_sent_value.store(responses_sent_value.load() + 1);
    }
}

} // namespace htcontroller::modbus_task

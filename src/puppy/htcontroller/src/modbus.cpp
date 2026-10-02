#include "modbus.hpp"

#include "hal.hpp"
#include "timing.h"

#include <array>
#include <atomic>
#include <cstring>
#include <htcontroller/modbus.hpp>
#include <modbus/modbus.hpp>

namespace htcontroller::modbus_task {

namespace {

    using StatusRegs = ::htcontroller::modbus::Status;

    std::atomic<uint32_t> last_request_ms_value { 0 };

    template <typename Block>
    constexpr bool is_op_in_range(const uint16_t address, const size_t count) {
        return address >= Block::address && (address + count) <= (Block::address + sizeof(Block) / sizeof(uint16_t));
    }

    StatusRegs build_status() {
        return StatusRegs {
            .node_state = ::htcontroller::modbus::node_state_operational,
            .uptime_s = static_cast<uint16_t>(ticks_ms() / 1000),
            .fault_flags = 0,
        };
    }

    struct Logic final : public ::modbus::Callbacks {
        [[nodiscard]] ::modbus::ServerAddress server_address() const final {
            return ::modbus::ServerAddress::htcontroller;
        }

        Status read_registers(const uint16_t address, std::span<uint16_t> out) final {
            if (is_op_in_range<StatusRegs>(address, out.size())) {
                const auto status = build_status();
                const auto offset = address - StatusRegs::address;
                memcpy(out.data(), reinterpret_cast<const uint8_t *>(&status) + offset * sizeof(uint16_t), out.size_bytes());
                return Status::Ok;
            }
            return Status::IllegalAddress;
        }

        Status write_registers(const uint16_t, std::span<const uint16_t>) final {
            return Status::IllegalAddress;
        }
    };

} // namespace

uint32_t last_request_ms() {
    return last_request_ms_value.load();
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

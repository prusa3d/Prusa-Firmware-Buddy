/// @file
/// RTU codec for the camera Modbus slave — pure functions, no state.
#pragma once

#include <cstdint>
#include <modbus/modbus.hpp>
#include <modbus/server_address.hpp>
#include <utility>

namespace camera {

constexpr uint16_t buddy3d_camera_modbus_addr = std::to_underlying(modbus::ServerAddress::camera);
constexpr uint32_t frame_idle_timeout_ms = 2; ///< ms of bus silence before a frame is considered complete

enum class ModbusFunction : uint8_t {
    read_holding_registers = 0x03,
    write_multiple_registers = 0x10,
};

/// Classified Modbus RTU frame from the camera (caller verifies CRC before parse_frame).
struct ParsedFrame {
    enum class Type : uint8_t {
        invalid, ///< wrong address or malformed frame
        exception, ///< FC | 0x80; exception_code valid
        read_response, ///< FC03 response; count + data valid
        write_ack, ///< FC16 echo without data; address + count valid
        write_request, ///< FC16 with payload; address + count + data valid
    };

    Type type = Type::invalid; // classification of the frame
    uint8_t function = 0; // function code without the 0x80 exception bit
    uint8_t exception_code = 0; // valid if type == exception
    uint16_t address = 0; // register start address
    uint16_t count = 0; // number of registers
    const uint8_t *data = nullptr; ///< big-endian register payload (into caller's buffer)
};

/// Extract a big-endian 16-bit register value from byte buffer at register index i.
uint16_t reg_at(const uint8_t *data, size_t i);

/// Classify an RTU frame. `len` includes the 2 CRC bytes; caller verifies CRC first.
ParsedFrame parse_frame(const uint8_t *frame, size_t len);

/// Copy one ready frame to `out`, leave any trailing bytes in `rx_buf`.
size_t take_ready_frame(uint8_t *rx_buf, uint8_t &rx_len, uint32_t rx_last_byte_ms, uint8_t *out, size_t out_cap);

/// Map a proxy FC03 response frame to Status; copies register values into read_regs.
modbus::Callbacks::Status proxy_read_status(const ParsedFrame &frame, uint16_t *read_regs, size_t read_count);

/// Build a Modbus RTU PDU (without CRC) into buf. Returns bytes written, or 0 on error.
size_t build_modbus_request(uint8_t *buf, size_t buf_size, ModbusFunction fc, uint16_t address, uint16_t count, const uint16_t *values = nullptr);

} // namespace camera

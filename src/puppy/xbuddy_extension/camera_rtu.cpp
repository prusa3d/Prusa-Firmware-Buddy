#include "camera_rtu.hpp"

#include <cstring>
#include <freertos/timing.hpp>
#include <utility>

using Status = modbus::Callbacks::Status;

namespace camera {

namespace {
    Status map_modbus_exception(uint8_t code) {
        switch (code) {
        case 1:
            return Status::IllegalFunction;
        case 2:
            return Status::IllegalAddress;
        case 3:
            return Status::IllegalValue;
        case 6:
            return Status::SlaveDeviceBusy;
        default:
            return Status::SlaveDeviceFailure;
        }
    }

    // Expected total RTU frame length incl. CRC; 0 = not enough header bytes to decide yet.
    size_t expected_rtu_frame_len(const uint8_t *buf, size_t available) {
        if (available < 2) {
            return 0;
        }

        const uint8_t fc = buf[1];
        if ((fc & 0x80) != 0) {
            return 5; // addr + FC|0x80 + code + CRC(2)
        }

        if (fc == std::to_underlying(ModbusFunction::read_holding_registers)) {
            return available >= 3 ? 3u + buf[2] + 2u : 0; // header(3) + data + CRC(2)
        }

        if (fc == std::to_underlying(ModbusFunction::write_multiple_registers)) {
            if (available < 7) {
                return 0;
            }
            // Ambiguous at byte 6: CRC_lo of an 8-byte write_ack, or byte_count of write_request.
            // Prefer write_request only when byte 6 matches count*2 (and count != 0).
            const uint8_t expected_bc = ((buf[4] << 8u) | buf[5]) * 2u;
            return expected_bc > 0 && buf[6] == expected_bc ? 9u + expected_bc : 8u;
        }
        return 0;
    }

    // Bytes at the front of `buf` that form one ready frame; 0 if still incomplete.
    size_t ready_frame_len(const uint8_t *buf, size_t len, uint32_t last_byte_ms) {
        if (len == 0) {
            return 0;
        }
        const size_t expected = expected_rtu_frame_len(buf, len);
        if (expected > 0 && len >= expected) {
            return expected;
        }
        // Incomplete, unknown or too short to classify — flush on idle so stray bytes cannot prefix the next frame
        return freertos::millis() - last_byte_ms >= frame_idle_timeout_ms ? len : 0;
    }

} // namespace

uint16_t reg_at(const uint8_t *data, size_t i) {
    return (data[2 * i] << 8) | data[2 * i + 1];
}

ParsedFrame parse_frame(const uint8_t *frame, size_t len) {
    ParsedFrame out;
    if (len < 4 || frame[0] != buddy3d_camera_modbus_addr) {
        return out;
    }

    const uint8_t fc = frame[1];
    out.function = fc & 0x7F;

    if ((fc & 0x80) != 0) {
        out.exception_code = frame[2];
        out.type = ParsedFrame::Type::exception;
        return out;
    }

    if (fc == std::to_underlying(ModbusFunction::read_holding_registers)) {
        const uint8_t bc = frame[2];
        if (bc == 0 || bc % 2u != 0 || len < 3u + bc + 2u) { // header(3) + data + CRC(2)
            return out;
        }
        out.count = bc / 2u;
        out.data = frame + 3;
        out.type = ParsedFrame::Type::read_response;
        return out;
    }

    if (fc == std::to_underlying(ModbusFunction::write_multiple_registers)) {
        if (len < 8) { // addr+FC+addr(2)+count(2)+CRC(2)
            return out;
        }
        out.address = (frame[2] << 8) | frame[3];
        out.count = (frame[4] << 8) | frame[5];
        if (len == 8) {
            out.type = ParsedFrame::Type::write_ack;
            return out;
        }
        const uint8_t bc = frame[6];
        if (bc != out.count * 2u || len < 9u + bc) { // addr + FC + addr(2) + count(2) + bc(1) + data + CRC(2)
            return out;
        }
        out.data = frame + 7;
        out.type = ParsedFrame::Type::write_request;
        return out;
    }

    return out;
}

// Copy one ready frame to `out`, leave trailing bytes in `rx_buf`.
size_t take_ready_frame(uint8_t *rx_buf, uint8_t &rx_len, uint32_t rx_last_byte_ms, uint8_t *out, size_t out_cap) {
    const size_t n = ready_frame_len(rx_buf, rx_len, rx_last_byte_ms);
    if (n == 0 || n > out_cap) {
        return 0;
    }
    memcpy(out, rx_buf, n);
    rx_len = static_cast<uint8_t>(rx_len - n);

    if (rx_len > 0) {
        memmove(rx_buf, rx_buf + n, rx_len);
    }
    return n;
}

Status proxy_read_status(const ParsedFrame &frame, uint16_t *read_regs, size_t read_count) {
    if (frame.type == ParsedFrame::Type::exception) {
        return map_modbus_exception(frame.exception_code);
    }

    if (frame.type != ParsedFrame::Type::read_response || read_regs == nullptr || frame.count != read_count) {
        return Status::IllegalValue;
    }

    for (size_t i = 0; i < read_count; ++i) {
        read_regs[i] = reg_at(frame.data, i);
    }
    return Status::Ok;
}

size_t build_modbus_request(uint8_t *buf, size_t buf_size, ModbusFunction fc, uint16_t address, uint16_t count, const uint16_t *values) {
    if (!buf || buf_size < 6) {
        return 0;
    }

    size_t i = 0;
    buf[i++] = buddy3d_camera_modbus_addr;
    buf[i++] = std::to_underlying(fc);
    buf[i++] = address >> 8;
    buf[i++] = address & 0xFF;
    buf[i++] = count >> 8;
    buf[i++] = count & 0xFF;

    if (fc == ModbusFunction::write_multiple_registers) {
        const size_t data_bytes = size_t { count } * 2u;
        if (buf_size < i + 1 + data_bytes) {
            return 0;
        }

        buf[i++] = data_bytes;
        for (uint16_t idx = 0; idx < count; ++idx) {
            const uint16_t v = values ? values[idx] : 0;
            buf[i++] = v >> 8;
            buf[i++] = v & 0xFF;
        }
    }

    return i;
}

} // namespace camera

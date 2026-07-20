#include "camera.hpp"
#include "tusb.h"
#include <freertos/timing.hpp>
#include <modbus/modbus.hpp>
#include <optional>
#include <raii/lock_guard.hpp>
#include <utility>

using Status = modbus::Callbacks::Status;

namespace camera {

namespace {
    constexpr uint32_t buddy3d_camera_boot_time_ms = 20000; // max wait for boot_ack before reporting timeout
    constexpr uint8_t modbus_fc03_request_size = 8; // FC03 request frame: slave+FC+addr+count+CRC
    constexpr uint32_t buddy3d_camera_proxy_timeout_ms = 200; // uncached FC03 wait
    constexpr uint32_t buddy3d_camera_long_write_timeout_ms = 5000; // async FC16 ACK wait

    std::optional<CameraModbus::CameraStatus> to_camera_status(uint16_t value) {
        switch (static_cast<CameraStatusValue>(value)) {
        case CameraStatusValue::boot_ack:
            return CameraModbus::CameraStatus::ok;
        }

        return std::nullopt;
    }

} // namespace

size_t RxFrameBuffer::read_from_cdc(uint8_t idx, uint32_t now) {
    LockGuard lock { mutex };
    const size_t space = modbus_rxtx_buff_size - len;
    if (space == 0) {
        tuh_cdc_read_clear(idx);
        return 0;
    }

    const size_t bytes = tuh_cdc_read(idx, &buf[len], space);
    len = static_cast<uint8_t>(len + bytes);
    if (bytes > 0) {
        last_byte_ms = now;
    }
    return bytes;
}

void LongWrite::start(uint16_t addr, uint16_t cnt) {
    this->addr.store(addr, std::memory_order_relaxed);
    count.store(cnt, std::memory_order_relaxed);
    start_ms.store(freertos::millis(), std::memory_order_relaxed);
    status.store(LongWriteStatus::in_progress, std::memory_order_relaxed);
    pending.store(true, std::memory_order_release);
}

void LongWrite::on_ack() {
    pending.store(false, std::memory_order_relaxed);
    status.store(LongWriteStatus::ok, std::memory_order_relaxed);
}

void LongWrite::on_timeout() {
    pending.store(false, std::memory_order_relaxed);
    status.store(LongWriteStatus::timeout, std::memory_order_relaxed);
}

void LongWrite::abort(LongWriteStatus reason) {
    pending.store(false, std::memory_order_relaxed);
    status.store(reason, std::memory_order_relaxed);
}

size_t RxFrameBuffer::take_frame(uint8_t *out, size_t cap) {
    return take_ready_frame(buf, len, last_byte_ms, out, cap);
}

CameraModbus &CameraModbus::instance() {
    static CameraModbus s_obj;
    return s_obj;
}

CameraModbus::CameraModbus()
    : proxy_active(false)
    , camera_status(CameraStatus::unknown)
    , cdc_idx(invalid_cdc_idx)
    , boot_start_ms(0) {
}

void CameraModbus::camera_start_booting(uint8_t idx) {
    cdc_idx.store(idx, std::memory_order_relaxed);
    camera_status.store(CameraStatus::booting, std::memory_order_relaxed);
    boot_start_ms.store(freertos::millis(), std::memory_order_relaxed);
    reg_cache.invalidate();
}

void CameraModbus::camera_disconnected(uint8_t idx) {
    if (cdc_idx.load(std::memory_order_relaxed) != idx) {
        return;
    }

    cdc_idx.store(invalid_cdc_idx, std::memory_order_relaxed);
    camera_status.store(CameraStatus::offline, std::memory_order_relaxed);
    if (long_write.pending.load(std::memory_order_relaxed)) {
        long_write.abort(LongWriteStatus::path_unavailable);
    }

    reg_cache.invalidate();
}

bool CameraModbus::usb_send_modbus_pdu(uint8_t *pdu, size_t pdu_len, bool activate_proxy) {
    const uint8_t idx = cdc_idx.load(std::memory_order_relaxed);
    if (idx == invalid_cdc_idx || pdu_len + 2 > modbus_rxtx_buff_size) {
        return false;
    }

    if (activate_proxy) {
        // Do not preempt cache reads — caller must return SlaveDeviceBusy instead.
        {
            LockGuard lock { rx_frame_buf.mutex };
            if (reg_cache.refresh_in_progress()) {
                return false;
            }

            rx_frame_buf.clear_keeping_pending([this](const uint8_t *f, size_t n) { route_rx_frame(f, n); });
            proxy_active.store(true, std::memory_order_release);
        }
        rx_data_sem.try_acquire_for(0); // clear stale RX signal so the wait loop starts clean
    }

    const uint16_t crc = modbus::compute_crc(std::span<const std::byte>(reinterpret_cast<const std::byte *>(pdu), pdu_len));
    pdu[pdu_len] = crc & 0xFF;
    pdu[pdu_len + 1] = crc >> 8;

    const uint32_t written = tuh_cdc_write(idx, pdu, pdu_len + 2);
    tuh_cdc_write_flush(idx);
    if (written != pdu_len + 2) {
        if (activate_proxy) {
            LockGuard lock { rx_frame_buf.mutex };
            proxy_active.store(false, std::memory_order_release);
        }

        return false;
    }

    return true;
}

Status CameraModbus::proxy_wait_response(uint16_t *read_regs, size_t read_count) {
    const uint32_t start_ms = freertos::millis();
    Status result = Status::GatewayTargetTimeout;

    while (freertos::millis() - start_ms < buddy3d_camera_proxy_timeout_ms) {
        if (cdc_idx.load(std::memory_order_relaxed) == invalid_cdc_idx) {
            result = Status::GatewayPathUnavailable;
            break;
        }

        rx_data_sem.try_acquire_for(frame_idle_timeout_ms + 1);
        uint8_t local[modbus_rxtx_buff_size];
        size_t n = 0;
        {
            LockGuard lock { rx_frame_buf.mutex };
            n = rx_frame_buf.take_frame(local, sizeof(local));
        }
        if (n == 0) {
            continue;
        }

        const auto frame = std::span<const std::byte>(reinterpret_cast<const std::byte *>(local), n);
        if (modbus::compute_crc(frame) != 0) {
            continue;
        }

        const ParsedFrame parsed = parse_frame(local, n);

        // FC16 (ACK / exception / status push) is not the FC03 reply — route it and keep waiting
        if (parsed.function == std::to_underlying(ModbusFunction::write_multiple_registers)) {
            handle_camera_frame(parsed);
            continue;
        }

        result = proxy_read_status(parsed, read_regs, read_count);
        break;
    }

    {
        LockGuard lock { rx_frame_buf.mutex };
        rx_frame_buf.clear_keeping_pending([this](const uint8_t *f, size_t n) { route_rx_frame(f, n); });
        proxy_active.store(false, std::memory_order_release);
    }
    return result;
}

Status CameraModbus::read_registers(uint16_t address, std::span<uint16_t> out) {
    // Single-register reads of the mirrored boot status and the extension-local long-write status are answered locally.
    if (out.size() == 1) {
        if (address == reg::boot_status) {
            out[0] = std::to_underlying(camera_status.load(std::memory_order_relaxed));
            return Status::Ok;
        }
        if (address == reg::long_write_status) {
            out[0] = std::to_underlying(long_write.status.load(std::memory_order_relaxed));
            return Status::Ok;
        }
    }

    constexpr size_t max_proxy_regs = (modbus_rxtx_buff_size - 5) / 2;
    if (out.size() > max_proxy_regs) {
        return Status::IllegalValue;
    }

    // If the request is empty, return Ok.
    if (out.empty()) {
        return Status::Ok;
    }

    // Check if the request is already in the cache.
    if (reg_cache.lookup(address, out)) {
        return Status::Ok;
    }

    // USB path busy with cache refresh — ask Buddy to retry later
    if (reg_cache.refresh_in_progress()) {
        return Status::SlaveDeviceBusy;
    }

    // No camera CDC
    if (cdc_idx.load(std::memory_order_relaxed) == invalid_cdc_idx) {
        return Status::GatewayPathUnavailable;
    }

    if (!reg_cache.reachable()) {
        // Camera ready but no successful FC03 yet → Busy; still booting/offline → timeout
        return is_camera_ready() ? Status::SlaveDeviceBusy : Status::GatewayTargetTimeout;
    }

    // FC03 request is fixed-size; the (possibly long) response lands in rx_frame_buf.
    uint8_t pdu[modbus_fc03_request_size];
    const size_t pdu_len = build_modbus_request(pdu, sizeof(pdu), ModbusFunction::read_holding_registers, address,
        static_cast<uint16_t>(out.size()), nullptr);
    if (pdu_len == 0) {
        return Status::IllegalValue;
    }

    // Send the request over USB and wait for the response.
    if (!usb_send_modbus_pdu(pdu, pdu_len, true)) {
        // Race: cache started between the check above and claiming the USB path
        if (reg_cache.refresh_in_progress()) {
            return Status::SlaveDeviceBusy;
        }
        return Status::GatewayPathUnavailable;
    }

    return proxy_wait_response(out.data(), out.size());
}

Status CameraModbus::write_registers(uint16_t address, std::span<const uint16_t> in) {
    // Return early if there is nothing to write.
    if (in.empty()) {
        return Status::Ok;
    }

    // Longer frame would not fit the TinyUSB TX FIFO
    if (in.size() > CAMERA_MAX_WRITE_REGS) {
        return Status::IllegalValue;
    }

    // Long write already in progress
    if (long_write.pending.load(std::memory_order_relaxed)) {
        return Status::SlaveDeviceBusy;
    }

    // USB path busy with cache refresh — ask Buddy to retry later
    if (reg_cache.refresh_in_progress()) {
        return Status::SlaveDeviceBusy;
    }

    // No camera CDC
    if (cdc_idx.load(std::memory_order_relaxed) == invalid_cdc_idx) {
        long_write.status.store(LongWriteStatus::path_unavailable, std::memory_order_relaxed);
        return Status::GatewayPathUnavailable;
    }

    // Build FC16 request
    uint8_t pdu[modbus_rxtx_buff_size];
    const size_t pdu_len = build_modbus_request(pdu, sizeof(pdu), ModbusFunction::write_multiple_registers, address, static_cast<uint16_t>(in.size()), in.data());
    if (pdu_len == 0) {
        long_write.status.store(LongWriteStatus::protocol_error, std::memory_order_relaxed);
        return Status::IllegalValue;
    }

    // Set pending under mutex so cache refresh cannot start a FC03 on the same wire
    {
        LockGuard lock { rx_frame_buf.mutex };
        if (reg_cache.refresh_in_progress()) {
            return Status::SlaveDeviceBusy;
        }

        long_write.start(address, static_cast<uint16_t>(in.size()));
    }

    // Send over USB (ACK comes async via handle_camera_frame)
    if (!usb_send_modbus_pdu(pdu, pdu_len, false)) {
        long_write.abort(LongWriteStatus::path_unavailable);
        return Status::GatewayPathUnavailable;
    }

    return Status::Ok;
}

[[noreturn]] void CameraModbus::run() {
    for (;;) {
        tuh_task_ext(2, false);

        // Check camera boot timeout
        if (camera_status.load(std::memory_order_relaxed) == CameraStatus::booting) {
            const uint32_t elapsed = freertos::millis() - boot_start_ms.load(std::memory_order_relaxed);
            if (elapsed >= buddy3d_camera_boot_time_ms) {
                camera_status.store(CameraStatus::timeout, std::memory_order_relaxed);
            }
        }

        // Check long write timeout
        if (long_write.pending.load(std::memory_order_acquire)) {
            const uint32_t elapsed = freertos::millis() - long_write.start_ms.load(std::memory_order_relaxed);
            if (elapsed >= buddy3d_camera_long_write_timeout_ms) {
                long_write.on_timeout();
            }
        }

        // Periodic cache refresh — one round-robin entry when due.
        // Also runs after boot timeout: a successful read proves the camera is up even if its boot_ack was lost.
        const CameraStatus status = camera_status.load(std::memory_order_relaxed);
        if ((status == CameraStatus::ok || status == CameraStatus::timeout)
            && !proxy_active.load(std::memory_order_acquire)
            && !long_write.pending.load(std::memory_order_acquire)) {
            if (const auto next = reg_cache.pick_next_due(freertos::millis())) {
                refresh_one_cache_entry(*next);
            }
        }

        // Drain one complete unsolicited frame from the RX buffer (if any)
        LockGuard lock { rx_frame_buf.mutex };
        if (!proxy_active.load(std::memory_order_acquire)) {
            uint8_t local[modbus_rxtx_buff_size];
            const size_t n = rx_frame_buf.take_frame(local, sizeof(local));
            if (n > 0) {
                route_rx_frame(local, n);
            }
        }
    }
}

void CameraModbus::process_usb_rx(uint8_t idx) {
    if (idx != cdc_idx.load(std::memory_order_relaxed)) {
        tuh_cdc_read_clear(idx);
        return;
    }

    if (rx_frame_buf.read_from_cdc(idx, freertos::millis()) > 0) {
        // Coalesce: BinarySemaphore::release() BSODs if a permit is already present
        rx_data_sem.try_acquire_for(0);
        rx_data_sem.release();
    }
}

void CameraModbus::handle_register_write(uint16_t address, uint16_t value) {
    if (address != reg::boot_status) {
        return;
    }

    const auto status = to_camera_status(value);
    if (!status) {
        return;
    }

    camera_status.store(*status, std::memory_order_relaxed);
    // Any valid camera status means it's reachable; not just boot_ack
    reg_cache.set_reachable(true);
}

/*
 * boot ACK frame example: 24 10 80 00 00 01 02 00 01 40 C9
 * [0]=slave  [1]=FC16  [2-3]=addr(0x8000)  [4-5]=count(1)  [6]=byte_count(2)  [7-8]=value(1)  [9-10]=CRC
 */
void CameraModbus::handle_camera_frame(const ParsedFrame &frame) {
    switch (frame.type) {

    case ParsedFrame::Type::exception:
        if (frame.function == std::to_underlying(ModbusFunction::write_multiple_registers)
            && long_write.pending.load(std::memory_order_acquire)) {
            long_write.abort(LongWriteStatus::camera_error);
        }
        break;

    case ParsedFrame::Type::write_ack:
        if (long_write.pending.load(std::memory_order_acquire)
            && frame.address == long_write.addr.load(std::memory_order_relaxed)
            && frame.count == long_write.count.load(std::memory_order_relaxed)) {
            long_write.on_ack();
        }
        break;

    case ParsedFrame::Type::write_request:
        for (uint16_t i = 0; i < frame.count; i++) {
            handle_register_write(frame.address + i, reg_at(frame.data, i));
        }
        break;

    default:
        break;
    }
}

bool CameraModbus::is_camera_ready() const {
    return camera_status.load(std::memory_order_relaxed) == CameraStatus::ok;
}

void CameraModbus::route_rx_frame(const uint8_t *frame, size_t n) {
    const auto bytes = std::span<const std::byte>(reinterpret_cast<const std::byte *>(frame), n);
    if (modbus::compute_crc(bytes) == 0) {
        handle_camera_frame(parse_frame(frame, n));
    }
}

bool CameraModbus::try_consume_cache_response(uint8_t entry_idx) {
    const auto &entry = RegisterCache::entry(entry_idx);
    uint8_t local[modbus_rxtx_buff_size];
    const size_t n = rx_frame_buf.take_frame(local, sizeof(local));
    if (n == 0) {
        return false;
    }
    if (modbus::compute_crc(std::span<const std::byte>(reinterpret_cast<const std::byte *>(local), n)) != 0) {
        return false;
    }

    const ParsedFrame frame = parse_frame(local, n);
    if (frame.type == ParsedFrame::Type::read_response && frame.count == entry.count) {
        reg_cache.store_be(entry_idx, frame.data);
        return true;
    }

    // Unsolicited camera write / long-write ACK arrived during cache read — handle it normally.
    handle_camera_frame(frame);
    return false;
}

void CameraModbus::refresh_one_cache_entry(uint8_t entry_idx) {
    const uint8_t idx = cdc_idx.load(std::memory_order_relaxed);
    if (idx == invalid_cdc_idx) {
        return;
    }

    const auto &entry = RegisterCache::entry(entry_idx);

    uint8_t pdu[modbus_fc03_request_size];
    const size_t pdu_len = build_modbus_request(pdu, sizeof(pdu), ModbusFunction::read_holding_registers, entry.address, entry.count);
    if (pdu_len == 0) {
        return;
    }

    // Uncached Buddy reads see SlaveDeviceBusy instead of preempting this refresh.
    reg_cache.set_refresh_in_progress(true);

    {
        LockGuard lock { rx_frame_buf.mutex };
        if (proxy_active.load(std::memory_order_acquire) || long_write.pending.load(std::memory_order_acquire)) {
            reg_cache.set_refresh_in_progress(false);
            return;
        }
        rx_frame_buf.clear_keeping_pending([this](const uint8_t *f, size_t n) { route_rx_frame(f, n); });
    }

    if (!usb_send_modbus_pdu(pdu, pdu_len, false)) {
        reg_cache.set_refresh_in_progress(false);
        return;
    }

    // Wait for response (keep pumping USB events)
    const uint32_t start = freertos::millis();
    bool got_response = false;
    while (freertos::millis() - start < cache_read_timeout_ms) {
        tuh_task_ext(2, false);
        {
            LockGuard lock { rx_frame_buf.mutex };
            got_response = try_consume_cache_response(entry_idx);
        }
        if (got_response) {
            break;
        }
    }

    reg_cache.set_refresh_in_progress(false);

    const uint32_t now = freertos::millis();
    if (got_response) {
        reg_cache.on_success(entry_idx, now);
        CameraStatus expected = CameraStatus::timeout;
        camera_status.compare_exchange_strong(expected, CameraStatus::ok, std::memory_order_relaxed);
    } else {
        reg_cache.on_fail(entry_idx, now);
    }
}

} // namespace camera

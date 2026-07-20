/// @file
#pragma once

#include <modbus/modbus.hpp>
#include <atomic>
#include <cstdint>
#include <freertos/binary_semaphore.hpp>
#include <freertos/mutex.hpp>
#include <modbus/server_address.hpp>
#include "camera_cache.hpp"
#include "camera_registers.hpp"
#include "camera_rtu.hpp"
#include "usb.hpp"

namespace camera {

using usb::invalid_cdc_idx;

constexpr uint8_t modbus_rxtx_buff_size = 80; // RX/TX buffer size for Modbus RTU frames

struct LongWrite {
    std::atomic<LongWriteStatus> status { LongWriteStatus::idle };
    std::atomic<bool> pending { false };
    std::atomic<uint16_t> addr { 0 };
    std::atomic<uint16_t> count { 0 };
    std::atomic<uint32_t> start_ms { 0 };

    void start(uint16_t addr, uint16_t cnt);
    void on_ack();
    void on_timeout();
    void abort(LongWriteStatus reason);
};

/// RX byte buffer for one Modbus RTU wire; owns its mutex.
/// read_from_cdc() locks internally — safe from TinyUSB callbacks.
/// take_frame() / clear_keeping_pending() must be called with mutex already held.
class RxFrameBuffer {
public:
    size_t read_from_cdc(uint8_t idx, uint32_t now); ///< tuh_cdc_read into buf; 0 if none/full
    size_t take_frame(uint8_t *out, size_t cap); ///< call under mutex

    /// Under mutex: deliver each ready frame to on_frame, then drop leftovers.
    template <typename Fn>
    void clear_keeping_pending(Fn &&on_frame) {
        uint8_t local[modbus_rxtx_buff_size];
        for (;;) {
            const size_t n = take_frame(local, sizeof(local));
            if (n == 0) {
                break;
            }
            on_frame(local, n);
        }
        len = 0;
    }

    mutable freertos::Mutex mutex;

private:
    uint8_t buf[modbus_rxtx_buff_size] {};
    uint8_t len { 0 };
    uint32_t last_byte_ms { 0 };
};

/// RS485 Modbus camera slave (0x24): boot status and long-write status are answered locally,
/// selected registers are served from the cache, the rest is proxied over USB CDC.
class CameraModbus final : public modbus::Callbacks {
public:
    /// Camera lifecycle only (local + boot_status pushes; a successful cache read after boot timeout also means ok).
    enum class CameraStatus : uint8_t {
        unknown = 0,
        booting = 1,
        ok = 2,
        offline = 3,
        timeout = 4,
        error = 5,
    };

    static CameraModbus &instance();

    modbus::ServerAddress server_address() const final { return modbus::ServerAddress::camera; }
    Status read_registers(uint16_t address, std::span<uint16_t> out) final;
    Status write_registers(uint16_t address, std::span<const uint16_t> in) final;

    [[noreturn]] void run();
    void camera_start_booting(uint8_t cdc_idx);
    void camera_disconnected(uint8_t cdc_idx);
    void process_usb_rx(uint8_t idx);

    CameraStatus get_camera_status() const { return camera_status.load(std::memory_order_relaxed); }
    uint8_t get_camera_cdc_idx() const { return cdc_idx.load(std::memory_order_relaxed); }

private:
    CameraModbus();

    void handle_camera_frame(const ParsedFrame &frame);
    void handle_register_write(uint16_t address, uint16_t value);

    bool usb_send_modbus_pdu(uint8_t *pdu, size_t pdu_len, bool activate_proxy);
    Status proxy_wait_response(uint16_t *read_regs, size_t read_count);

    bool is_camera_ready() const;
    bool try_consume_cache_response(uint8_t entry_idx);
    void refresh_one_cache_entry(uint8_t entry_idx);
    void route_rx_frame(const uint8_t *frame, size_t len); ///< CRC-check + handle; call under mutex

    std::atomic<bool> proxy_active;
    RxFrameBuffer rx_frame_buf;

    std::atomic<CameraStatus> camera_status;
    std::atomic<uint8_t> cdc_idx;
    LongWrite long_write;
    std::atomic<uint32_t> boot_start_ms;

    RegisterCache reg_cache;

    freertos::BinarySemaphore rx_data_sem;
};

} // namespace camera

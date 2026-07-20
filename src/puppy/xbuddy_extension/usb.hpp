#pragma once

#include <inplace_vector.hpp>
#include <modbus/modbus.hpp>
#include <cstdint>
#include <freertos/mutex.hpp>
#include <modbus/server_address.hpp>

namespace usb {

static constexpr uint8_t max_devices = 1; // = CFG_TUH_DEVICE_MAX

constexpr uint8_t invalid_cdc_idx = 0xFF;

enum class DeviceType : uint8_t {
    unknown = 0,
    camera = 1, ///< Buddy3D camera USB-UART adapter
};

/// Silicon Labs CP2102 (camera adapter)
constexpr uint16_t vid_cp210x = 0x10C4;
constexpr uint16_t pid_cp2102 = 0xEA60;

/// WCH CH343 (camera adapter)
constexpr uint16_t vid_ch343 = 0x1A86;
constexpr uint16_t pid_ch343 = 0x55D3;

constexpr bool is_camera(uint16_t vid, uint16_t pid) {
    return (vid == vid_cp210x && pid == pid_cp2102)
        || (vid == vid_ch343 && pid == pid_ch343);
}

struct DeviceInfo {
    uint16_t vid;
    uint16_t pid;
    uint8_t cdc_idx;
    DeviceType type;
};

class UsbRegistry final : public modbus::Callbacks {
public:
    static UsbRegistry &instance();

    modbus::ServerAddress server_address() const final { return modbus::ServerAddress::usb; }
    modbus::Callbacks::Status read_registers(uint16_t address, std::span<uint16_t> out) final;
    modbus::Callbacks::Status write_registers(uint16_t address, std::span<const uint16_t> in) final;

    void device_mounted(uint8_t cdc_idx, uint16_t vid, uint16_t pid);
    void device_unmounted(uint8_t cdc_idx);

private:
    UsbRegistry() = default;
    static DeviceType classify_device(uint16_t vid, uint16_t pid);
    uint16_t device_status_for(const DeviceInfo &d) const;
    DeviceInfo *get_device_by_cdc_idx(uint8_t cdc_idx);
    const DeviceInfo *get_device_by_cdc_idx(uint8_t cdc_idx) const;
    const DeviceInfo *get_device_by_ordinal(uint8_t ordinal) const;

    mutable freertos::Mutex mutex; ///< guards devices (usb_task writes, main_task Modbus reads)
    stdext::inplace_vector<DeviceInfo, max_devices> devices;
};

} // namespace usb

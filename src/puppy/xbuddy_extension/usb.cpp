#include "usb.hpp"
#include "camera.hpp"
#include "cyphal_application.hpp"
#include "hal.hpp"
#include <raii/lock_guard.hpp>
#include <string.h>
#include <utility>

namespace usb {

// Modbus register map (slave 0x25, read-only). Device records are spaced 0x100 registers apart.
static constexpr uint16_t reg_usb_mounted_count = 0xC000; // number of currently mounted devices
static constexpr uint16_t reg_usb_device_stride = 0x100; // address spacing between device records
static constexpr uint16_t reg_usb_device_field_count = 5; // fields per device: CDC, VID, PID, type, status
static constexpr uint16_t reg_usb_device_by_index_base = 0xC100; // first device record starts here
static constexpr uint16_t reg_usb_device_by_index_last = reg_usb_device_by_index_base + (max_devices - 1) * reg_usb_device_stride + reg_usb_device_field_count - 1;
static constexpr uint16_t reg_usb_device_status_na = 0xFFFF; // no status available for this device

UsbRegistry &UsbRegistry::instance() {
    static UsbRegistry s_obj;
    return s_obj;
}

DeviceType UsbRegistry::classify_device(uint16_t vid, uint16_t pid) {
    if (is_camera(vid, pid)) {
        return DeviceType::camera;
    }

    return DeviceType::unknown;
}

void UsbRegistry::device_mounted(uint8_t cdc_idx, uint16_t vid, uint16_t pid) {
    LockGuard lock { mutex };

    if (DeviceInfo *d = get_device_by_cdc_idx(cdc_idx)) {
        d->vid = vid;
        d->pid = pid;
        d->type = classify_device(vid, pid);
        return;
    }

    DeviceInfo *added = devices.try_emplace_back(DeviceInfo {
        .vid = vid,
        .pid = pid,
        .cdc_idx = cdc_idx,
        .type = classify_device(vid, pid),
    });
    if (added == nullptr) {
        cyphal::application().log_from_app("WARN: XBE: USB device registry full, ignoring device");
    }
}

void UsbRegistry::device_unmounted(uint8_t cdc_idx) {
    LockGuard lock { mutex };

    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].cdc_idx == cdc_idx) {
            devices.erase(devices.begin() + i);
            return;
        }
    }
}

const DeviceInfo *UsbRegistry::get_device_by_ordinal(uint8_t ordinal) const {
    if (ordinal >= devices.size()) {
        return nullptr;
    }
    return &devices[ordinal];
}

DeviceInfo *UsbRegistry::get_device_by_cdc_idx(uint8_t cdc_idx) {
    for (auto &d : devices) {
        if (d.cdc_idx == cdc_idx) {
            return &d;
        }
    }
    return nullptr;
}

const DeviceInfo *UsbRegistry::get_device_by_cdc_idx(uint8_t cdc_idx) const {
    for (const auto &d : devices) {
        if (d.cdc_idx == cdc_idx) {
            return &d;
        }
    }
    return nullptr;
}

modbus::Callbacks::Status UsbRegistry::read_registers(uint16_t address, std::span<uint16_t> out) {
    using Status = modbus::Callbacks::Status;
    LockGuard lock { mutex };

    for (size_t i = 0; i < out.size(); ++i) {
        const uint16_t addr = address + i;
        uint16_t &reg = out[i];

        if (addr == reg_usb_mounted_count) {
            reg = static_cast<uint16_t>(devices.size());
            continue;
        }

        if (addr >= reg_usb_device_by_index_base && addr <= reg_usb_device_by_index_last) {
            const uint16_t offset = addr - reg_usb_device_by_index_base;
            const uint8_t ordinal = offset / reg_usb_device_stride;
            const uint8_t field = offset % reg_usb_device_stride;
            if (field >= reg_usb_device_field_count) {
                return Status::IllegalAddress;
            }
            const DeviceInfo *d = get_device_by_ordinal(ordinal);
            if (d == nullptr) {
                return Status::IllegalAddress;
            }

            switch (field) {
            case 0:
                reg = d->cdc_idx;
                break;
            case 1:
                reg = d->vid;
                break;
            case 2:
                reg = d->pid;
                break;
            case 3:
                reg = std::to_underlying(d->type);
                break;
            case 4:
                reg = device_status_for(*d);
                break;
            default:
                return Status::IllegalAddress;
            }
            continue;
        }

        return Status::IllegalAddress;
    }

    return Status::Ok;
}

modbus::Callbacks::Status UsbRegistry::write_registers(uint16_t, std::span<const uint16_t>) {
    return modbus::Callbacks::Status::IllegalFunction;
}

uint16_t UsbRegistry::device_status_for(const DeviceInfo &d) const {
    if (d.type == DeviceType::camera) {
        if (d.cdc_idx == camera::CameraModbus::instance().get_camera_cdc_idx()) {
            return std::to_underlying(camera::CameraModbus::instance().get_camera_status());
        }
    }

    return reg_usb_device_status_na;
}

} // namespace usb

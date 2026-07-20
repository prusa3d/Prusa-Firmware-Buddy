#pragma once

#include <cstdint>

namespace camera {

// Camera Modbus holding-register map
// Write-only command registers live in 0x90xx; FC03 on them should return IllegalFunction/IllegalAddress.
namespace reg {

    // Extension-local: never forwarded to the camera.
    constexpr uint16_t long_write_status = 0xA000; // last async FC16 result (FC03 count=1)

    // Mirrored locally: camera may push via FC16; extension answers FC03 (not proxied).
    constexpr uint16_t boot_status = 0x8000; // CameraStatusValue (count=1); 0x8001–0x800F reserved

    // Holding registers (FC03 and/or FC16), proxied or cached by the extension.
    // Camera identity comes first and its addresses never change; new registers are only appended.
    constexpr uint16_t fw_version = 0x8010; // count=3: major, minor, patch → 0x8010–0x8012
    constexpr uint16_t serial_num = 0x8013; // count=2: hi_word, lo_word → 0x8013–0x8014
    constexpr uint16_t token = 0x8015; // count=10, 20B ASCII, 2 chars/reg → 0x8015–0x801E
    constexpr uint16_t fingerprint = 0x801F; // count=20, 40B ASCII, 2 chars/reg → 0x801F–0x8032 (read-only)
    constexpr uint16_t wifi_status = 0x8033; // count=1, see WifiStatus (read-only)
    constexpr uint16_t fw_update_status = 0x8034; // count=1, not implemented yet
    constexpr uint16_t ir_mode = 0x8035; // count=1, see IrMode
    constexpr uint16_t ssid = 0x8036; // count=16, 32B ASCII → 0x8036–0x8045
    constexpr uint16_t password = 0x8046; // count=32, max 63 chars ASCII → 0x8046–0x8065
    constexpr uint16_t photo_interval = 0x8066; // count=1, seconds (write range 10–600)
    constexpr uint16_t sd_card_status = 0x8067; // count=1, see SdStatus (read-only)
    constexpr uint16_t timelapse_job_name = 0x8068; // max count=32, 64B ASCII → 0x8068–0x8087
    constexpr uint16_t timelapse_video_status = 0x8088; // count=1: 0=idle,1=in_progress,2=done,3=failed
    constexpr uint16_t webrtc = 0x8089; // count=1, see OnOff
    constexpr uint16_t rtsp = 0x808A; // count=1, see OnOff
    constexpr uint16_t volume = 0x808B; // count=1, % (5–100)
    constexpr uint16_t sd_card_space = 0x808C; // count=6 MB words → 0x808C–0x8091 (read-only)
    constexpr uint16_t wifi_ip_address = 0x8092; // count=2 → 0x8092–0x8093 (read-only)
    constexpr uint16_t wifi_mac_address = 0x8094; // count=3 → 0x8094–0x8096 (read-only)
    constexpr uint16_t timelapse_mode = 0x8097; // count=1: 1=off,2=time,3=trigger,4=change_z
    constexpr uint16_t timelapse_enable = 0x8098; // count=1: 0=off, 1=on
    constexpr uint16_t eth_status = 0x8099; // count=1, see EthStatus (read-only)
    constexpr uint16_t eth_ip_address = 0x809A; // count=2 → 0x809A–0x809B (read-only)
    constexpr uint16_t eth_mac_address = 0x809C; // count=3 → 0x809C–0x809E (read-only)

    // Write-only commands (FC16);
    constexpr uint16_t reboot = 0x9010; // count=1, any value
    constexpr uint16_t upgrade = 0x9011; // count=1, any value
    constexpr uint16_t wifi_connect = 0x9012; // count=1, any value — connect with stored SSID/PWD
    constexpr uint16_t timelapse_take_photo = 0x9013; // count=1, any value
    constexpr uint16_t timelapse_make_video = 0x9014; // count=1, not implemented yet
    constexpr uint16_t printing_status = 0x9015; // count=1, see printer_status.h
    constexpr uint16_t timelapse_change_z = 0x9016; // count=1, units: 0.01 mm
    constexpr uint16_t trigger_ai = 0x9017; // count=3: X,Y,Z in 0.01 mm → 0x9017–0x9019

} // namespace reg

// Wire values for reg::ir_mode
enum class IrMode : uint16_t {
    off = 1,
    on = 2,
    automatic = 3,
};

// Wire values for reg::wifi_status
enum class WifiStatus : uint16_t {
    module_missing = 0,
    missing_cfg = 1,
    missing_ssid = 2,
    missing_pwd = 3,
    cfg_ok_disconnected = 4,
    connected = 5,
    connect_failed = 6,
};

// Wire values for reg::eth_status (PHY always present)
enum class EthStatus : uint16_t {
    disconnected = 0, // no link
    link = 1, // link up, no IP
    link_ip = 2, // link up + IP assigned
};

// Shared 0/1 mode for RTSP / WebRTC
enum class OnOff : uint16_t {
    off = 0,
    on = 1,
};

// Wire values for reg::sd_card_status
enum class SdStatus : uint16_t {
    not_detected = 0, // card not present / not mounted
    detected_ro = 1, // mounted, read-only
    detected_rw = 2, // mounted, read-write, sufficient space
    detected_full = 3, // mounted, read-write, low space
};

// Values pushed by the camera into reg::boot_status (FC16).
enum class CameraStatusValue : uint16_t {
    boot_ack = 1,
};

// Values returned by reg::long_write_status (extension-local, never forwarded to camera)
enum class LongWriteStatus : uint16_t {
    idle = 0,
    in_progress = 1,
    ok = 2,
    camera_error = 3,
    timeout = 4,
    path_unavailable = 5,
    protocol_error = 6,
};

} // namespace camera

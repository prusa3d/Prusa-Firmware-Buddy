#pragma once

#include <cstdint>

namespace modbus {

enum class ServerAddress : uint8_t {
    // Note: sorted alphabetically by server name, not by address

    ac_controller = 0xdb,
    anfc0 = 0xdd,
    anfc1 = 0xde,
    camera = 0x24, // 0x1a + 10
    htcontroller = 0x20, // 0x1a + 6
    indx_head = 0x22, // 0x1a + 8
    invalid = 0xff,
    mmu = 0xdc,
    tool_offset_sensor = 0xdf,
    usb = 0x25, // 0x1a + 11
    xbuddy_extension = 0x21, // 0x1a + 7
    xl_can = 0x23, // 0x1a + 9
};

}

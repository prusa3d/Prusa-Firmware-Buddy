#include "ethernetif.h"
#include "otp.hpp"
#include <bsod/bsod.h>
#include <logging/log.hpp>
#include <option/allow_missing_otp.h>

LOG_COMPONENT_REF(Network);

uint8_t *ethernetif_get_mac() {
    // The view refers into the cached OTP, so the pointer stays valid for the netif.
    if (const auto mac = otp_get_mac_address(); mac.has_value()) {
        return const_cast<uint8_t *>(mac->data());
    }
#if ALLOW_MISSING_OTP()
    static uint8_t blank_mac[sizeof(MAC_addr::mac)] = { 0 };
    return blank_mac;
#else
    bsod("otp_get_mac_address");
#endif
}

extern "C" void log_dropped_packet_rx(size_t len) {
    log_warning(Network, "pbuf_alloc_rx(%zu) failed on eth, dropping packet", len);
}

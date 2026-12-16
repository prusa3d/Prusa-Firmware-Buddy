/// @file
/// Trigger scenarios for the backported lwIP TCP and DHCP fixes. Each runs one
/// attack sequence; failures are reported through lwip_check.h and the assert
/// hook in arch/cc.h.
#pragma once

#include <lwip/arch.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Removes every TCP pcb left over from a scenario (and checks no TCP pcb or segment leaked).
void scenarios_teardown(void);
/// lwIP 3b94c1ab: out-of-order segment straddling the receive window edge.
void scenario_ooseq_straddling_rxwin(u16_t local_port);
/// lwIP 777e6d40: FIN at the window edge copied into a window-trimmed segment.
void scenario_fin_at_rxwin_edge(u16_t local_port);
/// lwIP adbc5b5f: SYN on the segment that completes the handshake, with out-of-order data.
void scenario_syn_on_handshake_ack(u16_t listen_port);
/// lwIP 6a3a9442: ACK sequence-number checks in SYN_RCVD.
void scenario_syn_rcvd_ack_seq_window(void);
/// lwIP 73b45e26: an option longer than two pbufs is skipped without reading past a
/// pbuf (AddressSanitizer sees such a read), and the options after it are parsed.
void scenario_dhcp_option_spanning_pbufs(void);

#ifdef __cplusplus
}
#endif

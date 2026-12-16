/// @file
/// lwIP options for the host regression tests. The TCP receive path matches the
/// firmware (`include/buddy/lwipopts.h`): MSS, window, out-of-order queue, SACK
/// and Buddy's ooseq limiter. The rest is set up for a single-threaded host run:
/// NO_SYS, and every pool allocation through malloc so AddressSanitizer sees
/// reads past a pbuf.
#pragma once

#include <stdint.h>

#define NO_SYS                     1
#define SYS_LIGHTWEIGHT_PROT       0
#define LWIP_NETCONN               0
#define LWIP_SOCKET                0
#define LWIP_IPV4                  1
#define LWIP_IPV6                  0
#define LWIP_ARP                   1
#define LWIP_ETHERNET              1
#define LWIP_DHCP                  1
#define LWIP_DNS                   0
#define LWIP_IGMP                  0
#define LWIP_RAW                   0
#define LWIP_SINGLE_NETIF          0
#define LWIP_NETIF_STATUS_CALLBACK 0
#define LWIP_NETIF_LINK_CALLBACK   0

#define MEM_LIBC_MALLOC 1
#define MEMP_MEM_MALLOC 1
#define PBUF_POOL_SIZE  64

#define LWIP_STATS         1
#define LWIP_STATS_DISPLAY 0
#define MEMP_STATS         1
#define TCP_STATS          1

// Must match include/buddy/lwipopts.h, or the tests stop covering the firmware.
#define TCP_MSS                        1024
#define TCP_WND                        (8 * TCP_MSS)
#define TCP_SND_BUF                    (2 * TCP_MSS)
#define LWIP_WND_SCALE                 0
#define TCP_RCV_SCALE                  0
#define TCP_OVERSIZE                   128
#define TCP_QUEUE_OOSEQ                1
#define LWIP_TCP_SACK_OUT              1
#define LWIP_CHECKSUM_ON_COPY          1
#define LWIP_DISABLE_TCP_SANITY_CHECKS 1
#define MEMP_NUM_TCP_PCB               12

struct tcp_pcb;
#ifdef __cplusplus
extern "C" {
#endif
uint32_t buddy_ooseq_bytes_limit(const struct tcp_pcb *pcb);
uint16_t buddy_ooseq_pbufs_limit(const struct tcp_pcb *pcb);
#ifdef __cplusplus
}
#endif
#define TCP_OOSEQ_BYTES_LIMIT(pcb) buddy_ooseq_bytes_limit(pcb)
#define TCP_OOSEQ_PBUFS_LIMIT(pcb) buddy_ooseq_pbufs_limit(pcb)

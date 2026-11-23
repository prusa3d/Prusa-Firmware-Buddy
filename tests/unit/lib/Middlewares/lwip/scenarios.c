/// @file
/// Trigger scenarios for the lwIP fixes backported from upstream. The window-edge
/// scenarios are upstream's regression tests (3b94c1ab, 777e6d40) parameterised by
/// the local port, so they run both as an inbound pcb (port below 1024, which
/// Buddy's ooseq limiter keeps tightest) and as an outbound one. The SYN_RCVD
/// ACK-window test is upstream's (6a3a9442). The handshake-SYN (adbc5b5f) and DHCP
/// (73b45e26) scenarios are written from the fixes themselves.
#include "scenarios.h"

#include "tcp/tcp_helper.h"

#include <lwip/dhcp.h>
#include <lwip/prot/dhcp.h>
#include <lwip/prot/ethernet.h>
#include <lwip/prot/iana.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/udp.h>
#include <lwip/stats.h>
#include <string.h>

void scenarios_teardown(void) {
    tcp_remove_all();
}

// lwIP keeps registered netifs in a global list, so the scenarios share one that
// outlives them all.
static struct netif netif;

static char data_full_wnd[TCP_WND + TCP_MSS];

static void fill_data(void) {
    for (int i = 0; i < (int)sizeof(data_full_wnd); i++) {
        data_full_wnd[i] = (char)i;
    }
}

static int tcp_oos_count(const struct tcp_pcb *pcb) {
    int num = 0;
    for (struct tcp_seg *seg = pcb->ooseq; seg != NULL; seg = seg->next) {
        num++;
    }
    return num;
}

void scenario_ooseq_straddling_rxwin(u16_t local_port) {
    struct test_tcp_counters counters;

    fill_data();
    test_tcp_init_netif(&netif, NULL, &test_local_ip, &test_netmask);
    memset(&counters, 0, sizeof(counters));
    counters.expected_data_len = TCP_WND;
    counters.expected_data = data_full_wnd;

    struct tcp_pcb *pcb = test_tcp_new_counters_pcb(&counters);
    EXPECT_RET(pcb != NULL);
    tcp_set_state(pcb, ESTABLISHED, &test_local_ip, &test_remote_ip, local_port, TEST_REMOTE_PORT);
    pcb->rcv_nxt = 0x8000;

    // Out-of-order segment that starts inside the window and ends 300 bytes
    // past its right edge, small enough for the inbound limiter to queue it.
    const u16_t straddle_off = (u16_t)(pcb->rcv_wnd - 200);
    struct pbuf *p_straddle = tcp_create_rx_segment(pcb, &data_full_wnd[straddle_off], 500, straddle_off, 0, TCP_ACK);
    EXPECT_RET(p_straddle != NULL);
    test_tcp_input(p_straddle, &netif);
    EXPECT(tcp_oos_count(pcb) == 1);

    const u16_t fill_len = (u16_t)(pcb->rcv_wnd - 100);
    struct pbuf *p_inseq = tcp_create_rx_segment(pcb, &data_full_wnd[0], fill_len, 0, 0, TCP_ACK);
    EXPECT_RET(p_inseq != NULL);
    test_tcp_input(p_inseq, &netif);

    EXPECT(counters.err_calls == 0);
    EXPECT(pcb->ooseq == NULL);
    EXPECT(counters.recved_bytes == TCP_WND);
    tcp_abort(pcb);
}

void scenario_fin_at_rxwin_edge(u16_t local_port) {
    struct test_tcp_counters counters;

    fill_data();
    test_tcp_init_netif(&netif, NULL, &test_local_ip, &test_netmask);
    memset(&counters, 0, sizeof(counters));
    counters.expected_data_len = TCP_WND - 1;
    counters.expected_data = data_full_wnd;

    struct tcp_pcb *pcb = test_tcp_new_counters_pcb(&counters);
    EXPECT_RET(pcb != NULL);
    tcp_set_state(pcb, ESTABLISHED, &test_local_ip, &test_remote_ip, local_port, TEST_REMOTE_PORT);
    pcb->rcv_wnd = TCP_WND;
    const u32_t initial_rcv_nxt = pcb->rcv_nxt;

    // A FIN at the last sequence number inside the window, out of order.
    struct pbuf *p_fin = tcp_create_rx_segment(pcb, NULL, 0, TCP_WND - 1, 0, TCP_ACK | TCP_FIN);
    EXPECT_RET(p_fin != NULL);
    test_tcp_input(p_fin, &netif);
    EXPECT(tcp_oos_count(pcb) == 1);

    // An in-sequence segment one byte longer than the window.
    struct pbuf *p_ovr = tcp_create_rx_segment(pcb, data_full_wnd, TCP_WND + 1, 0, 0, TCP_ACK);
    EXPECT_RET(p_ovr != NULL);
    test_tcp_input(p_ovr, &netif);

    EXPECT(pcb->ooseq == NULL);
    EXPECT(pcb->rcv_nxt == initial_rcv_nxt + TCP_WND);
    EXPECT(counters.recved_bytes == TCP_WND - 1);
    EXPECT(counters.close_calls == 1);
    EXPECT(counters.err_calls == 0);
    tcp_abort(pcb);
}

// The child inherits the listener's callback argument, the scenario's counters.
static err_t counters_accept(void *arg, struct tcp_pcb *newpcb, err_t err) {
    LWIP_UNUSED_ARG(arg);
    LWIP_UNUSED_ARG(err);
    tcp_recv(newpcb, test_tcp_counters_recv);
    tcp_err(newpcb, test_tcp_counters_err);
    return ERR_OK;
}

static struct tcp_pcb *find_child(u16_t remote_port) {
    for (struct tcp_pcb *pcb = tcp_active_pcbs; pcb != NULL; pcb = pcb->next) {
        if (pcb->remote_port == remote_port) {
            return pcb;
        }
    }
    return NULL;
}

// Static, because the child's error callback may write it after an early return.
static struct test_tcp_counters handshake_counters;

void scenario_syn_on_handshake_ack(u16_t listen_port) {
    ip_addr_t remote = test_remote_ip;
    ip_addr_t local = test_local_ip;
    const u16_t remote_port = 40000;
    const u16_t len = 400;

    fill_data();
    test_tcp_init_netif(&netif, NULL, &test_local_ip, &test_netmask);
    memset(&handshake_counters, 0, sizeof(handshake_counters));

    struct tcp_pcb *listen_pcb = tcp_new();
    EXPECT_RET(listen_pcb != NULL);
    EXPECT_RET(tcp_bind(listen_pcb, &netif.ip_addr, listen_port) == ERR_OK);
    listen_pcb = tcp_listen(listen_pcb);
    EXPECT_RET(listen_pcb != NULL);
    tcp_arg(listen_pcb, &handshake_counters);
    tcp_accept(listen_pcb, counters_accept);

    struct pbuf *p = tcp_create_segment(&remote, &local, remote_port, listen_port, NULL, 0, 100000, 0, TCP_SYN);
    EXPECT_RET(p != NULL);
    test_tcp_input(p, &netif);
    struct tcp_pcb *pcb = find_child(remote_port);
    EXPECT_RET(pcb != NULL);
    EXPECT_RET(pcb->state == SYN_RCVD);

    // The third segment of the handshake carries SYN as well, with data that
    // ends exactly at the receive window's right edge, out of order. Counting
    // the SYN, its sequence space is one byte longer than the window allows.
    const u32_t rcv_nxt = pcb->rcv_nxt;
    const u32_t off = pcb->rcv_wnd - len;
    p = tcp_create_segment(&remote, &local, remote_port, listen_port, &data_full_wnd[off], len, rcv_nxt + off, pcb->snd_nxt, TCP_SYN | TCP_ACK);
    EXPECT_RET(p != NULL);
    test_tcp_input(p, &netif);
    pcb = find_child(remote_port);
    EXPECT(pcb != NULL && pcb->state == SYN_RCVD);

    // Only an unpatched stack completes the handshake here; filling the gap then
    // runs the oversized segment out of the out-of-order queue.
    if (pcb != NULL && pcb->state == ESTABLISHED) {
        p = tcp_create_segment(&remote, &local, remote_port, listen_port, data_full_wnd, off, rcv_nxt, pcb->snd_nxt, TCP_ACK);
        EXPECT_RET(p != NULL);
        test_tcp_input(p, &netif);
    }

    pcb = find_child(remote_port);
    if (pcb != NULL) {
        tcp_abort(pcb);
    }
    tcp_close(listen_pcb);
}

static err_t accept_count_cb(void *arg, struct tcp_pcb *newpcb, err_t err) {
    LWIP_UNUSED_ARG(newpcb);
    LWIP_UNUSED_ARG(err);
    (*(u8_t *)arg)++;
    return ERR_OK;
}

void scenario_syn_rcvd_ack_seq_window(void) {
    struct test_tcp_txcounters txcounters;
    ip_addr_t src_addr = test_remote_ip;
    u8_t accept_count = 0;
    u16_t remote_port = 12345;
    // One below the left edge, the left edge, the last byte in the window,
    // the excluded right edge, and one beyond the right edge.
    static const u8_t out_of_window[] = { 1, 0, 0, 1, 1 };

    test_tcp_init_netif(&netif, &txcounters, &test_local_ip, &test_netmask);

    struct tcp_pcb *listen_pcb = tcp_new();
    EXPECT_RET(listen_pcb != NULL);
    // Upstream's port; the ooseq limiter treats it as outbound, which this test does not depend on.
    EXPECT(tcp_bind(listen_pcb, &netif.ip_addr, 1234) == ERR_OK);
    listen_pcb = tcp_listen(listen_pcb);
    EXPECT_RET(listen_pcb != NULL);
    struct tcp_pcb_listen *lpcb = (struct tcp_pcb_listen *)listen_pcb;
    tcp_arg(listen_pcb, &accept_count);
    tcp_accept(listen_pcb, accept_count_cb);

    for (int i = 0; i < (int)LWIP_ARRAYSIZE(out_of_window); i++, remote_port++) {
        struct pbuf *p = tcp_create_segment(&src_addr, &lpcb->local_ip, remote_port, lpcb->local_port, NULL, 0, 100000, 0, TCP_SYN);
        EXPECT_RET(p != NULL);
        test_tcp_input(p, &netif);
        struct tcp_pcb *pcb = find_child(remote_port);
        EXPECT_RET(pcb != NULL);
        EXPECT(pcb->state == SYN_RCVD);

        u32_t ack_seq;
        switch (i) {
        case 0:
            ack_seq = pcb->rcv_nxt - 1;
            break;
        case 1:
            ack_seq = pcb->rcv_nxt;
            break;
        case 2:
            ack_seq = pcb->rcv_nxt + pcb->rcv_wnd - 1;
            break;
        case 3:
            ack_seq = pcb->rcv_nxt + pcb->rcv_wnd;
            break;
        default:
            ack_seq = pcb->rcv_nxt + pcb->rcv_wnd + 1;
            break;
        }

        txcounters.num_tx_calls = 0;
        p = tcp_create_segment(&src_addr, &lpcb->local_ip, remote_port, lpcb->local_port, NULL, 0, ack_seq, pcb->snd_nxt, TCP_ACK);
        EXPECT_RET(p != NULL);
        test_tcp_input(p, &netif);

        if (out_of_window[i]) {
            EXPECT(pcb->state == SYN_RCVD);
            EXPECT(accept_count == (u8_t)i);
            EXPECT(txcounters.num_tx_calls == 1);
            txcounters.num_tx_calls = 0;
            p = tcp_create_segment(&src_addr, &lpcb->local_ip, remote_port, lpcb->local_port, NULL, 0, pcb->rcv_nxt, pcb->snd_nxt, TCP_ACK);
            EXPECT_RET(p != NULL);
            test_tcp_input(p, &netif);
        }

        EXPECT(pcb->state == ESTABLISHED);
        EXPECT(accept_count == (u8_t)(i + 1));
        tcp_abort(pcb);
    }

    tcp_close(listen_pcb);
}

void scenario_dhcp_option_spanning_pbufs(void) {
    static const u8_t hwaddr[ETH_HWADDR_LEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
    enum {
        head_len = DHCP_OPTIONS_OFS + 2, // message + cookie + option code and length
        option_len = 200, // spans the next 4 pbufs
        tail_pbufs = 4,
        tail_len = 60,
    };

    test_tcp_init_netif(&netif, NULL, &test_local_ip, &test_netmask);
    netif.mtu = 1500; // dhcp_start() refuses a netif too small for a DHCP message
    netif.hwaddr_len = sizeof(hwaddr);
    memcpy(netif.hwaddr, hwaddr, sizeof(hwaddr));
    EXPECT_RET(dhcp_start(&netif) == ERR_OK);
    const struct dhcp *dhcp = netif_dhcp_data(&netif);
    EXPECT_RET(dhcp != NULL);
    EXPECT_RET(dhcp->state == DHCP_STATE_SELECTING);

    struct udp_pcb *pcb = udp_pcbs;
    while (pcb != NULL && pcb->local_port != LWIP_IANA_PORT_DHCP_CLIENT) {
        pcb = pcb->next;
    }
    EXPECT_RET(pcb != NULL && pcb->recv != NULL);

    // An OFFER for our transaction whose first option runs over several pbufs; each
    // pbuf is its own allocation, so a read past one is visible to ASan.
    struct pbuf *p = pbuf_alloc(PBUF_RAW, head_len, PBUF_RAM);
    EXPECT_RET(p != NULL);
    memset(p->payload, 0, head_len);
    struct dhcp_msg *msg = (struct dhcp_msg *)p->payload;
    msg->op = DHCP_BOOTREPLY;
    msg->htype = LWIP_IANA_HWTYPE_ETHERNET;
    msg->hlen = sizeof(hwaddr);
    msg->xid = lwip_htonl(dhcp->xid);
    memcpy(msg->chaddr, hwaddr, sizeof(hwaddr));
    msg->cookie = PP_HTONL(DHCP_MAGIC_COOKIE);
    u8_t *head = (u8_t *)p->payload;
    head[DHCP_OPTIONS_OFS] = 224; // a private-use option, skipped by the parser
    head[DHCP_OPTIONS_OFS + 1] = option_len;

    for (int i = 0; i < tail_pbufs; i++) {
        struct pbuf *t = pbuf_alloc(PBUF_RAW, tail_len, PBUF_RAM);
        EXPECT_RET(t != NULL);
        memset(t->payload, 0xAB, tail_len);
        pbuf_cat(p, t);
    }
    // The options the OFFER needs come after the long one, so the client reacts to it
    // only if the parser got past it.
    const ip4_addr_t *server_ip = ip_2_ip4(&test_remote_ip);
    const u8_t tail_options[] = {
        DHCP_OPTION_MESSAGE_TYPE, 1, DHCP_OFFER,
        DHCP_OPTION_SERVER_ID, 4, ip4_addr1(server_ip), ip4_addr2(server_ip), ip4_addr3(server_ip), ip4_addr4(server_ip),
        DHCP_OPTION_END
    };
    EXPECT_RET(pbuf_take_at(p, tail_options, sizeof(tail_options), head_len + option_len) == ERR_OK);

    ip_addr_t server = test_remote_ip;
    // dhcp_recv() matches the reply to the netif it arrived on.
    ip_data.current_input_netif = &netif;
    pcb->recv(pcb->recv_arg, pcb, p, &server, LWIP_IANA_PORT_DHCP_SERVER);
    ip_data.current_input_netif = NULL;
    EXPECT(dhcp->state == DHCP_STATE_REQUESTING);

    dhcp_stop(&netif);
    dhcp_cleanup(&netif);
}

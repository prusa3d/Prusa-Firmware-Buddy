/// @file
/// Regression tests for the backported lwIP fixes, run in Buddy's TCP
/// configuration (window, MSS, out-of-order queue, ooseq limiter). On an
/// unpatched stack the TCP scenarios hit an LWIP_ASSERT, which the firmware turns
/// into a BSOD; here the assert hook records it and the test fails naming the
/// assert. The DHCP scenario's out-of-bounds read is caught by AddressSanitizer.
#include "scenarios.h"

#include <lwip/init.h>
#include <lwip/sys.h>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {

struct Failure {
    int count = 0;
    std::string first;
};

Failure assert_failure;
Failure expect_failure;

std::string file_name(const char *path) {
    const std::string p(path);
    return p.substr(p.rfind('/') + 1);
}

void record(Failure &failure, const std::string &what) {
    if (failure.count == 0) {
        failure.first = what;
    }
    ++failure.count;
}

/// Initialises lwIP once and resets the failure records for each test case.
struct LwipFixture {
    LwipFixture() {
        // lwip_init() must run only once: it re-adds the stack's timers on every call.
        [[maybe_unused]] static const bool initialized = [] {
            lwip_init();
            return true;
        }();
        assert_failure = {};
        expect_failure = {};
    }

    ~LwipFixture() {
        scenarios_teardown();
    }
};

// Buddy's ooseq limiter treats local ports below 1024 as inbound (PrusaLink) and
// the rest as outbound (Connect, downloads); the two get different queue limits.
constexpr u16_t inbound_port = 80;
constexpr u16_t outbound_port = 49152;

void check_clean() {
    INFO("first assert: " << assert_failure.first);
    CHECK(assert_failure.count == 0);
    INFO("first failed expectation: " << expect_failure.first);
    CHECK(expect_failure.count == 0);
}

} // namespace

extern "C" {

void lwip_test_assert_hook(const char *message, const char *file, int line) {
    record(assert_failure, file_name(file) + ":" + std::to_string(line) + " " + message);
}

void lwip_test_fail_at(const char *file, int line) {
    record(expect_failure, file_name(file) + ":" + std::to_string(line));
}

u32_t sys_now(void) {
    return 0;
}
}

TEST_CASE_METHOD(LwipFixture, "Out-of-order segment straddling the window edge (lwIP 3b94c1ab)", "[lwip][tcp]") {
    SECTION("inbound") {
        scenario_ooseq_straddling_rxwin(inbound_port);
        check_clean();
    }
    SECTION("outbound") {
        scenario_ooseq_straddling_rxwin(outbound_port);
        check_clean();
    }
}

TEST_CASE_METHOD(LwipFixture, "FIN at the window edge after trimming (lwIP 777e6d40)", "[lwip][tcp]") {
    SECTION("inbound") {
        scenario_fin_at_rxwin_edge(inbound_port);
        check_clean();
    }
    SECTION("outbound") {
        scenario_fin_at_rxwin_edge(outbound_port);
        check_clean();
    }
}

TEST_CASE_METHOD(LwipFixture, "SYN on the segment completing the handshake (lwIP adbc5b5f)", "[lwip][tcp]") {
    SECTION("inbound") {
        scenario_syn_on_handshake_ack(inbound_port);
        check_clean();
    }
    SECTION("outbound") {
        scenario_syn_on_handshake_ack(outbound_port);
        check_clean();
    }
}

TEST_CASE_METHOD(LwipFixture, "SYN_RCVD rejects ACKs outside the window (lwIP 6a3a9442)", "[lwip][tcp]") {
    scenario_syn_rcvd_ack_seq_window();
    check_clean();
}

TEST_CASE_METHOD(LwipFixture, "DHCP option spanning more than two pbufs (lwIP 73b45e26)", "[lwip][dhcp]") {
    scenario_dhcp_option_spanning_pbufs();
    check_clean();
}

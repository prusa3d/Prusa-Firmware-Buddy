# Regression tests for the backported lwIP fixes, in Buddy's TCP configuration.
#
# LWIP_TEST_LWIP_ROOT selects the lwIP tree to test. To show the tests failing on an older tree,
# point it at an export of that tree in a separate build directory: the value is cached.
set(LWIP_TEST_LWIP_ROOT
    "${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP"
    CACHE PATH "lwIP tree used by lwip_tests"
    )
set(lwip_src "${LWIP_TEST_LWIP_ROOT}/src")

add_executable(
  lwip_tests
  ${CMAKE_CURRENT_SOURCE_DIR}/lwip_tests.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/scenarios.c
  ${CMAKE_CURRENT_SOURCE_DIR}/tcp/tcp_helper.c
  ${CMAKE_SOURCE_DIR}/lib/WUI/ooseq_limit.cpp
  ${lwip_src}/core/init.c
  ${lwip_src}/core/def.c
  ${lwip_src}/core/inet_chksum.c
  ${lwip_src}/core/ip.c
  ${lwip_src}/core/mem.c
  ${lwip_src}/core/memp.c
  ${lwip_src}/core/netif.c
  ${lwip_src}/core/pbuf.c
  ${lwip_src}/core/stats.c
  ${lwip_src}/core/tcp.c
  ${lwip_src}/core/tcp_in.c
  ${lwip_src}/core/tcp_out.c
  ${lwip_src}/core/timeouts.c
  ${lwip_src}/core/udp.c
  ${lwip_src}/core/ipv4/dhcp.c
  ${lwip_src}/core/ipv4/etharp.c
  ${lwip_src}/core/ipv4/icmp.c
  ${lwip_src}/core/ipv4/ip4.c
  ${lwip_src}/core/ipv4/ip4_addr.c
  ${lwip_src}/core/ipv4/ip4_frag.c
  ${lwip_src}/netif/ethernet.c
  )

# The test directory comes first, so its buddy/lwipopts.h and arch/cc.h replace the firmware's. The
# firmware's own include/ and LwIP/system/ are deliberately not used.
target_include_directories(
  lwip_tests BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${lwip_src}/include
                            ${CMAKE_SOURCE_DIR}/lib/WUI
  )

# Every pool allocation is a separate malloc (lwipopts.h), so AddressSanitizer catches reads past a
# pbuf.
target_compile_options(lwip_tests PRIVATE -fsanitize=address -fno-omit-frame-pointer)
target_link_options(lwip_tests PRIVATE -fsanitize=address)

add_catch_test(lwip_tests)

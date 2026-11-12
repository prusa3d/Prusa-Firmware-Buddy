# Common dependencies for all tests
link_libraries(SG14 freertos_tests buddy_utils logging-mock)

file(GLOB AUTOMATA_GENERATORS ${PROJECT_ROOT_DIR}/utils/gen-automata/*.py)

add_custom_command(
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.cpp
         ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.h
  DEPENDS ${AUTOMATA_GENERATORS}
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_ROOT_DIR}/utils/gen-automata/http_client.py
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
  COMMENT "Generating http client automata"
  )
add_custom_target(
  generate-httpc-automata-tests-connect DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.cpp
                                                ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.h
  )
# Include directories shared by the base library and the executables built on it; only the
# configuration directory differs
set(CONNECT_TESTS_INCLUDE_DIRS
    include
    ${CMAKE_CURRENT_SOURCE_DIR}/mock
    ${CMAKE_CURRENT_BINARY_DIR}
    ${CMAKE_SOURCE_DIR}/tests/stubs # must be before ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_BINARY_DIR}/include
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/lang
    ${CMAKE_SOURCE_DIR}/src/connect
    ${CMAKE_SOURCE_DIR}/src/common
    ${CMAKE_SOURCE_DIR}/src/common/http
    ${CMAKE_SOURCE_DIR}/src/common/gcode
    ${CMAKE_SOURCE_DIR}/src/common/utils
    ${CMAKE_SOURCE_DIR}/src/common/marlin_server_types
    ${CMAKE_SOURCE_DIR}/src/persistent_stores
    ${CMAKE_SOURCE_DIR}/lib/jsmn
    ${CMAKE_SOURCE_DIR}/lib/WUI
    ${CMAKE_SOURCE_DIR}/lib/heatshrink
    ${CMAKE_SOURCE_DIR}/src/gui
    ${CMAKE_SOURCE_DIR}/include/usb_host
    ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/include
    ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/system
    ${CMAKE_SOURCE_DIR}/lib/libbgcode/src/LibBGCode
    ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src/
    ${CMAKE_BINARY_DIR}/lib/libbgcode/src/
    )
# Everything that does not depend on the tool configuration is built once and shared by the
# per-configuration executables. Its configuration headers are stubs that fail to compile, so a
# source that starts to depend on the configuration has to move to the per-configuration ones.
add_library(
  connect_tests_base OBJECT
  ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.cpp
  ${CMAKE_SOURCE_DIR}/src/common/automata/core.cpp
  ${CMAKE_SOURCE_DIR}/src/common/directory.cpp
  ${CMAKE_SOURCE_DIR}/src/common/crc32.cpp
  ${CMAKE_SOURCE_DIR}/src/common/error_code_mangle.cpp
  ${CMAKE_SOURCE_DIR}/src/common/json_encode.cpp
  ${CMAKE_SOURCE_DIR}/src/common/segmented_json.cpp
  ${CMAKE_SOURCE_DIR}/src/common/filepath_operation.cpp
  ${CMAKE_SOURCE_DIR}/src/common/filename_type.cpp
  ${CMAKE_SOURCE_DIR}/src/common/gcode/gcode_reader_any.cpp
  ${CMAKE_SOURCE_DIR}/src/common/gcode/gcode_reader_binary.cpp
  ${CMAKE_SOURCE_DIR}/src/common/gcode/gcode_reader_interface.cpp
  ${CMAKE_SOURCE_DIR}/src/common/gcode/gcode_reader_plaintext.cpp
  ${CMAKE_SOURCE_DIR}/src/common/gcode/gcode_buffer.cpp
  ${CMAKE_SOURCE_DIR}/src/common/gcode/meatpack.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/resp_parser.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/httpc.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/socket.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/connection.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/socket_connection_factory.cpp
  ${CMAKE_SOURCE_DIR}/src/common/stat_retry.cpp
  ${CMAKE_SOURCE_DIR}/src/common/random_sw.cpp
  ${CMAKE_SOURCE_DIR}/src/common/general_response.cpp
  ${CMAKE_SOURCE_DIR}/src/common/path_utils.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/e2ee.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/sha256_multiuse.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/movable_aes_context.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/key.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/decryptor.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/utils.cpp
  ${CMAKE_SOURCE_DIR}/src/common/e2ee/hmac.cpp
  ${CMAKE_SOURCE_DIR}/src/common/crash_dump/secret.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/hostname.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/download.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/monitor.cpp
  ${CMAKE_SOURCE_DIR}/src/buddy/storage.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/files.cpp
  ${CMAKE_SOURCE_DIR}/src/common/utils/string_builder.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/changed_path.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer_file_check.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer_recovery.cpp
  ${CMAKE_SOURCE_DIR}/src/common/str_utils.cpp
  ${CMAKE_SOURCE_DIR}/lib/heatshrink/heatshrink_decoder.c
  missing_functions_time.cpp
  hostname.cpp
  partial_file_mock.cpp
  gui_media_events_mock.cpp
  xbuddy_extension_mock.cpp
  side_strip_control_mock.cpp
  cancel_object_mock.cpp
  ${CMAKE_SOURCE_DIR}/tests/stubs/async_job/async_job.cpp
  ${CMAKE_SOURCE_DIR}/tests/stubs/jsmn_impl.c
  ${CMAKE_SOURCE_DIR}/tests/stubs/strlcpy.c
  ${CMAKE_SOURCE_DIR}/tests/stubs/printer_type.cpp
  # LwIP parts, built this way for the reason in tests/unit/lib/WUI/nhttp/CMakeLists.txt
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/missing_functions.c
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/get_sfn_path_stub.cpp
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/has_short_names_stub.cpp
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/altcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/altcp_tcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/def.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/pbuf.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ip.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4_addr.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/icmp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/etharp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4_frag.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/udp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/dns.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp_in.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp_out.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/timeouts.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/memp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/netif.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/netif/ethernet.c
  ${CMAKE_SOURCE_DIR}/src/feature/cork/tracker.cpp
  )
# Ahead of the directory-level global stubs, so the failing stubs cover their options too
target_include_directories(connect_tests_base BEFORE PRIVATE config/none)
target_include_directories(connect_tests_base PRIVATE . ${CONNECT_TESTS_INCLUDE_DIRS})
target_link_libraries(
  connect_tests_base
  PUBLIC mbedTLS
         bgcode_core
         raii
         xbuddy_extension
         otp
         random
         random_sw
         base64
         uuid
  )
add_dependencies(connect_tests_base generate-httpc-automata-tests-connect)
if(NOT WEBSOCKET)
  target_sources(connect_tests_base PRIVATE ${CMAKE_SOURCE_DIR}/src/transfers/decrypt.cpp)
endif()

# Tool structure is compile-time, so the tests are built once per tool configuration.
function(add_connect_tests target config)
  add_executable(
    ${target}
    ${CMAKE_SOURCE_DIR}/src/common/printer_model.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/background.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/render.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/command.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/planner.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/printer.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/sleep.cpp
    ${CMAKE_SOURCE_DIR}/src/connect/tools.cpp
    ${CMAKE_SOURCE_DIR}/src/transfers/download_order.cpp
    ${CMAKE_SOURCE_DIR}/src/transfers/transfer.cpp
    command.cpp
    missing_functions.cpp
    render.cpp
    printer.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/common/printer_state_mock.cpp
    )
  # Ahead of the directory-level global stubs, so a configuration can override an option they define
  target_include_directories(${target} BEFORE PRIVATE config/${config})
  target_include_directories(${target} PRIVATE . ${CONNECT_TESTS_INCLUDE_DIRS})
  target_link_libraries(${target} connect_tests_base)
  add_dependencies(${target} generate-httpc-automata-tests-connect)
  # The variants share test names, the prefix tells them apart
  add_catch_test(${target} TEST_PREFIX "${config}:")
endfunction()

add_connect_tests(connect_tests mmu)
add_connect_tests(connect_tests_toolchanger toolchanger)
add_connect_tests(connect_tests_single single)

# Planner tests are separate. They mock time and don't want to poison that for others.
add_executable(
  connect_planner_tests
  ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.cpp
  ${CMAKE_SOURCE_DIR}/src/common/automata/core.cpp
  ${CMAKE_SOURCE_DIR}/src/common/crc32.cpp
  ${CMAKE_SOURCE_DIR}/src/common/directory.cpp
  ${CMAKE_SOURCE_DIR}/src/common/error_code_mangle.cpp
  ${CMAKE_SOURCE_DIR}/src/common/json_encode.cpp
  ${CMAKE_SOURCE_DIR}/src/common/filepath_operation.cpp
  ${CMAKE_SOURCE_DIR}/src/common/filename_type.cpp
  ${CMAKE_SOURCE_DIR}/src/common/printer_model.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/resp_parser.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/httpc.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/socket.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/connection.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/socket_connection_factory.cpp
  ${CMAKE_SOURCE_DIR}/src/common/stat_retry.cpp
  ${CMAKE_SOURCE_DIR}/src/common/random_sw.cpp
  ${CMAKE_SOURCE_DIR}/src/common/general_response.cpp
  ${CMAKE_SOURCE_DIR}/src/common/path_utils.cpp
  ${CMAKE_SOURCE_DIR}/src/common/utils/string_builder.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/background.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/planner.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/command.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/printer.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/sleep.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/monitor.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/download.cpp
  ${CMAKE_SOURCE_DIR}/src/buddy/storage.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/files.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/changed_path.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/download_order.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer_file_check.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer_recovery.cpp
  ${CMAKE_SOURCE_DIR}/tests/stubs/jsmn_impl.c
  ${CMAKE_SOURCE_DIR}/tests/stubs/strlcpy.c
  ${CMAKE_SOURCE_DIR}/tests/stubs/printer_type.cpp
  ${CMAKE_SOURCE_DIR}/tests/unit/common/printer_state_mock.cpp
  time_mock.cpp
  missing_functions.cpp
  planner.cpp
  inline_download.cpp
  partial_file_mock.cpp
  gui_media_events_mock.cpp
  xbuddy_extension_mock.cpp
  side_strip_control_mock.cpp
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/library/aes.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/library/aesni.c
  # LwIP parts
  # See reason why we do it this way in
  # tests/unit/lib/WUI/nhttp/CMakeLists.txt
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/missing_functions.c
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/get_sfn_path_stub.cpp
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/has_short_names_stub.cpp
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/altcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/altcp_tcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/def.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/pbuf.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ip.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4_addr.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/icmp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/etharp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4_frag.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/udp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/dns.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp_in.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp_out.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/timeouts.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/memp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/netif.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/netif/ethernet.c
  ${CMAKE_SOURCE_DIR}/src/feature/cork/tracker.cpp
  )
# Tool structure is irrelevant here, any configuration does
target_include_directories(
  connect_planner_tests
  PRIVATE .
          config/mmu
          include
          ${CMAKE_CURRENT_SOURCE_DIR}/mock
          ${CMAKE_CURRENT_BINARY_DIR}
          ${CMAKE_SOURCE_DIR}/tests/stubs # must be before ${CMAKE_SOURCE_DIR}/include
          ${CMAKE_BINARY_DIR}/include
          ${CMAKE_SOURCE_DIR}/include
          ${CMAKE_SOURCE_DIR}/src/connect
          ${CMAKE_SOURCE_DIR}/src/common
          ${CMAKE_SOURCE_DIR}/src/common/http
          ${CMAKE_SOURCE_DIR}/src/common/marlin_server_types
          ${CMAKE_SOURCE_DIR}/src/common/utils
          ${CMAKE_SOURCE_DIR}/src/gui
          ${CMAKE_SOURCE_DIR}/src
          ${CMAKE_SOURCE_DIR}/src/lang
          ${CMAKE_SOURCE_DIR}/lib/jsmn
          ${CMAKE_SOURCE_DIR}/lib/WUI
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/include
          ${CMAKE_SOURCE_DIR}/include/usb_host
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/include
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/system
          ${CMAKE_SOURCE_DIR}/lib/libbgcode/src/LibBGCode
          ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src/
          ${CMAKE_BINARY_DIR}/lib/libbgcode/src/
  )
add_dependencies(connect_planner_tests generate-httpc-automata-tests-connect)

target_link_libraries(
  connect_planner_tests
  raii
  xbuddy_extension
  otp
  random
  random_sw
  uuid
  )

if(NOT WEBSOCKET)
  target_sources(connect_planner_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/transfers/decrypt.cpp)
endif()

add_executable(
  connect_registration_tests
  ${CMAKE_CURRENT_BINARY_DIR}/http_resp_automaton.cpp
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/library/aes.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/library/aesni.c
  ${CMAKE_SOURCE_DIR}/src/common/automata/core.cpp
  ${CMAKE_SOURCE_DIR}/src/common/crc32.cpp
  ${CMAKE_SOURCE_DIR}/src/common/error_code_mangle.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/connection.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/httpc.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/resp_parser.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/socket.cpp
  ${CMAKE_SOURCE_DIR}/src/common/http/socket_connection_factory.cpp
  ${CMAKE_SOURCE_DIR}/src/common/json_encode.cpp
  ${CMAKE_SOURCE_DIR}/src/common/filename_type.cpp
  ${CMAKE_SOURCE_DIR}/src/common/filepath_operation.cpp
  ${CMAKE_SOURCE_DIR}/src/common/printer_model.cpp
  ${CMAKE_SOURCE_DIR}/src/common/stat_retry.cpp
  ${CMAKE_SOURCE_DIR}/src/common/segmented_json.cpp
  ${CMAKE_SOURCE_DIR}/src/common/random_sw.cpp
  ${CMAKE_SOURCE_DIR}/src/common/path_utils.cpp
  ${CMAKE_SOURCE_DIR}/src/common/utils/string_builder.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/background.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/json_out.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/planner.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/printer.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/registrator.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/sleep.cpp
  ${CMAKE_SOURCE_DIR}/src/connect/status.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/download.cpp
  ${CMAKE_SOURCE_DIR}/src/buddy/storage.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/files.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/monitor.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/changed_path.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/download_order.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer_file_check.cpp
  ${CMAKE_SOURCE_DIR}/src/transfers/transfer_recovery.cpp
  ${CMAKE_SOURCE_DIR}/tests/stubs/strlcpy.c
  ${CMAKE_SOURCE_DIR}/tests/stubs/printer_type.cpp
  ${CMAKE_SOURCE_DIR}/tests/unit/common/printer_state_mock.cpp
  missing_functions.cpp
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/missing_functions.c
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/get_sfn_path_stub.cpp
  ${CMAKE_SOURCE_DIR}/tests/unit/lib/WUI/nhttp/has_short_names_stub.cpp
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/altcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/altcp_tcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/def.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/pbuf.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ip.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4_addr.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/icmp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/etharp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/ipv4/ip4_frag.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/udp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/dns.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp_in.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/tcp_out.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/timeouts.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/memp.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/core/netif.c
  ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/netif/ethernet.c
  ${CMAKE_SOURCE_DIR}/src/feature/cork/tracker.cpp
  registrator.cpp
  time_mock.cpp
  partial_file_mock.cpp
  gui_media_events_mock.cpp
  )
# Tool structure is irrelevant here, any configuration does
target_include_directories(
  connect_registration_tests
  PRIVATE .
          config/mmu
          include
          ${CMAKE_CURRENT_SOURCE_DIR}/mock
          ${CMAKE_CURRENT_BINARY_DIR}
          ${CMAKE_SOURCE_DIR}/tests/stubs
          ${CMAKE_BINARY_DIR}/include
          ${CMAKE_SOURCE_DIR}/include
          ${CMAKE_SOURCE_DIR}/src
          ${CMAKE_SOURCE_DIR}/src/lang
          ${CMAKE_SOURCE_DIR}/src/common
          ${CMAKE_SOURCE_DIR}/src/common/http
          ${CMAKE_SOURCE_DIR}/src/common/marlin_server_types
          ${CMAKE_SOURCE_DIR}/src/common/utils
          ${CMAKE_SOURCE_DIR}/src/gui
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/include
          ${CMAKE_SOURCE_DIR}/include/usb_host
          ${CMAKE_SOURCE_DIR}/lib/WUI
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/mbedtls/include
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/src/include
          ${CMAKE_SOURCE_DIR}/lib/Middlewares/Third_Party/LwIP/system
          ${CMAKE_SOURCE_DIR}/lib/libbgcode/src/LibBGCode
          ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src/
          ${CMAKE_BINARY_DIR}/lib/libbgcode/src/
  )
add_dependencies(connect_registration_tests generate-httpc-automata-tests-connect)

target_link_libraries(
  connect_registration_tests
  raii
  xbuddy_extension
  otp
  random
  random_sw
  uuid
  )

if(NOT WEBSOCKET)
  target_sources(connect_registration_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/transfers/decrypt.cpp)
endif()

add_catch_test(connect_planner_tests)
add_catch_test(connect_registration_tests)

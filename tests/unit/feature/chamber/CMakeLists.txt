add_executable(
  xl_chamber_cooling_tests
  ${CMAKE_SOURCE_DIR}/src/feature/chamber/fan_cooling.cpp
  ${CMAKE_SOURCE_DIR}/src/feature/chamber/xl_chamber_cooling.cpp fan_cooling_xl_tests.cpp
  xl_chamber_cooling_tests.cpp ../xbuddy_extension/chamber_filtration_stub.cpp
  )
target_link_libraries(xl_chamber_cooling_tests freertos_tests buddy_utils)
target_compile_options(xl_chamber_cooling_tests PRIVATE -include option_override_xl.hpp)
target_include_directories(
  xl_chamber_cooling_tests
  PRIVATE . ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/common
          ${CMAKE_SOURCE_DIR}/src/common/marlin_server_types ${CMAKE_SOURCE_DIR}/include
          ${CMAKE_BINARY_DIR}/include
  )
add_catch_test(xl_chamber_cooling_tests)

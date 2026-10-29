# Building blocks for firmware that has to survive a flipped bit: a redundant store for critical
# state and a register image check. HAL-free on purpose, so the same headers serve every board and
# the unit tests.

add_library(safety INTERFACE)

target_include_directories(safety INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

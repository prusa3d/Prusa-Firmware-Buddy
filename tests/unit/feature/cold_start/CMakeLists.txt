add_executable(cold_start_tests cold_start_tests.cpp)
target_include_directories(cold_start_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_catch_test(cold_start_tests)

add_executable(mbedtls_tests basic_constraints.cpp missing_functions.c)
target_include_directories(mbedtls_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(mbedtls_tests mbedTLS)
add_catch_test(mbedtls_tests)

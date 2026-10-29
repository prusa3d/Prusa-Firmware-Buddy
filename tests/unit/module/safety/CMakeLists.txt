add_executable(redundant_tests redundant_tests.cpp)

target_link_libraries(redundant_tests safety)

add_catch_test(redundant_tests)

add_executable(register_image_tests register_image_tests.cpp)

target_link_libraries(register_image_tests safety)

add_catch_test(register_image_tests)

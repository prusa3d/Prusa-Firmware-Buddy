add_executable(
  wastebin_volumes_tests ${CMAKE_SOURCE_DIR}/src/feature/wastebin_watcher/wastebin_volumes.cpp
                         wastebin_volumes_tests.cpp
  )
target_include_directories(wastebin_volumes_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_catch_test(wastebin_volumes_tests)

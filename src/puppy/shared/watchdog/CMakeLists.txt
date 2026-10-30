# Watchdog manager shared by the puppies that kick the hardware watchdog from one place on behalf of
# all their tasks. The puppy's HAL provides hal::watchdog::kick().
add_library(puppy_shared_watchdog INTERFACE)
target_sources(puppy_shared_watchdog INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/watchdog.cpp")
target_include_directories(
  puppy_shared_watchdog INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                  "${CMAKE_CURRENT_SOURCE_DIR}/../include"
  )
target_link_libraries(puppy_shared_watchdog INTERFACE buddy_utils)

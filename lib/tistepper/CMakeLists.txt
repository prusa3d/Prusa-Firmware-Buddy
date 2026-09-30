cmake_minimum_required(VERSION 3.20)

add_library(driver_tistepper drv8434s.cpp drv8452s.cpp drv_spi.cpp)
add_library(driver::tistepper ALIAS driver_tistepper)
target_include_directories(driver_tistepper INTERFACE .)
target_link_libraries(driver_tistepper PUBLIC Arduino::Core) # Required for digitalRead/Write
target_link_libraries(driver_tistepper PRIVATE BuddyHeaders bsod error_codes SG14)

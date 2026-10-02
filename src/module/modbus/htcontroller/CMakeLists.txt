add_library(htcontroller STATIC src/htcontroller/modbus.cpp)
target_link_libraries(htcontroller PUBLIC modbus)
target_include_directories(htcontroller PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

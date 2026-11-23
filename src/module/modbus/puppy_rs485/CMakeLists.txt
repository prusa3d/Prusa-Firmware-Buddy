# Half-duplex RS485 link shared by the puppies on the Modbus bus, register-level STM32G0/C0 code.
# INTERFACE, so the sources compile inside each puppy's firmware with that board's <device/hal.h>.
# The puppy's HAL sets up the clocks, the pins and the USART, and calls the interrupt entry points
# from its vector handlers.
add_library(modbus_puppy_rs485 INTERFACE)
target_sources(modbus_puppy_rs485 INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/puppy_rs485.cpp")
target_include_directories(modbus_puppy_rs485 INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(modbus_puppy_rs485 INTERFACE buddy_utils freertos bsod puppy_shared_gpio)

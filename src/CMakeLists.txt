# Modules are nice, so we can include them everywhere
add_subdirectory(module EXCLUDE_FROM_ALL)

if(BOARD IN_LIST BUDDY_BOARDS)
  target_include_directories(firmware PRIVATE .)

  add_subdirectory(device)
  add_subdirectory(segger)
  add_subdirectory(hw)
  add_subdirectory(logging)
  add_subdirectory(common)
  add_subdirectory(feature)

  if(HAS_ESP)
    add_subdirectory(buddy-esp-serial-flasher)
    target_link_libraries(firmware PRIVATE buddy-esp-serial-flasher)
  endif()

  add_subdirectory(freertos)
  add_subdirectory(persistent_stores)
  add_subdirectory(version)

  if(HEAP_INSTRUMENTATION_ENABLED)
    add_subdirectory(heap_instrumentation)
  endif()

  if(CONNECT OR WUI)
    add_subdirectory(transfers)
    add_subdirectory(state)
  endif()

  if(CONNECT)
    if(NOT WUI)
      message(FATAL_ERROR "Connect needs WUI!")
    endif()
    add_subdirectory(connect)
  endif()

  if(RESOURCES)
    add_subdirectory(resources)
  endif()

  if(BOOTLOADER)
    add_subdirectory(bootloader)
  endif()

  if(GUI)
    add_subdirectory(gui)
    add_subdirectory(guiapi)
  endif()

  if(HAS_PUPPIES)
    add_subdirectory(puppies)
  endif()

  if(HAS_LEDS)
    add_subdirectory(leds)
    target_link_libraries(firmware PRIVATE led_animation_controller)
  endif()

  add_subdirectory(buddy)
  add_subdirectory(lang)
  add_subdirectory(marlin_stubs)
  add_subdirectory(syslog)
  if(HAS_MMU2)
    add_subdirectory(mmu2)
  endif()

  add_subdirectory(semihosting)

  target_link_libraries(firmware PRIVATE base64)

  target_link_libraries(firmware PRIVATE FreeRTOS::CMSIS)
  if(HAS_DWARF OR HAS_INDX_HEAD)
    target_link_libraries(firmware PRIVATE fifo_decoder)
  endif()
  if(HAS_INDX_HEAD)
    target_link_libraries(firmware PRIVATE indx_head)
    target_link_libraries(Marlin PRIVATE indx_head)
  endif()
elseif(BOARD STREQUAL "DWARF")
  target_include_directories(firmware PRIVATE .)

  add_subdirectory(device)
  add_subdirectory(segger)
  add_subdirectory(hw)
  add_subdirectory(logging)
  add_subdirectory(common)

  add_subdirectory(freertos)
  add_subdirectory(puppy/dwarf)
  add_subdirectory(puppy/shared)

  target_link_libraries(
    firmware PRIVATE FreeRTOS::CMSIS accelerometer fifo_encoder modbus_puppy_rs485
                     puppy_shared_gpio
    )
elseif(BOARD STREQUAL "MODULARBED")
  target_include_directories(firmware PRIVATE .)

  add_subdirectory(device)
  add_subdirectory(segger)
  add_subdirectory(hw)
  add_subdirectory(logging)
  add_subdirectory(common)

  add_subdirectory(freertos)
  add_subdirectory(puppy/modularbed)
  add_subdirectory(puppy/shared)

  target_link_libraries(firmware PRIVATE FreeRTOS::CMSIS modbus_puppy_rs485 puppy_shared_gpio)
elseif(BOARD STREQUAL "XBUDDY_EXTENSION")
  add_subdirectory(freertos)
  add_subdirectory(puppy/xbuddy_extension)

elseif(BOARD STREQUAL "ANFC")
  add_subdirectory(freertos)
  add_subdirectory(puppy/anfc)
  add_subdirectory(puppy/honeybee_shared)
  add_subdirectory(can)

  add_subdirectory(logging)
  if(HAS_CYPHAL_LOGGING)
    target_link_libraries(firmware PRIVATE logging)
  else()
    target_link_libraries(firmware PRIVATE log_dev_null)
  endif()

elseif(BOARD STREQUAL "TOOL_OFFSET_SENSOR")
  add_subdirectory(freertos)
  add_subdirectory(puppy/tool_offset_sensor)
  add_subdirectory(puppy/honeybee_shared)
  add_subdirectory(can)

elseif(BOARD STREQUAL "INDX_HEAD")
  add_subdirectory(freertos)
  add_subdirectory(puppy/indx_head)
  add_subdirectory(puppy/shared/watchdog)

elseif(BOARD STREQUAL "HTCONTROLLER")
  add_subdirectory(freertos)
  add_subdirectory(puppy/htcontroller)
  add_subdirectory(puppy/shared/watchdog)
  add_subdirectory(puppy/shared/gpio)

elseif(BOARD STREQUAL "XL_DEV_KIT_XLB")
  target_include_directories(firmware PRIVATE .)

  add_subdirectory(device)
  add_subdirectory(segger)
  add_subdirectory(hw)
  add_subdirectory(logging)
  add_subdirectory(common)

  add_subdirectory(freertos)
  add_subdirectory(persistent_stores)
  add_subdirectory(xl_dev_kit)
  add_subdirectory(buddy)
  add_subdirectory(version)
  if(HAS_PUPPIES)
    add_subdirectory(puppies)
  endif()
  add_subdirectory(marlin_stubs)
else()
  message(FATAL_ERROR "Unknown board: ${BOARD}")
endif()

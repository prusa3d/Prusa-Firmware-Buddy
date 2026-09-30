add_library(
  FreeRTOS
  Source/croutine.c
  Source/event_groups.c
  Source/list.c
  Source/queue.c
  Source/stream_buffer.c
  Source/tasks.c
  Source/timers.c
  )

target_include_directories(FreeRTOS PUBLIC Source/include)

if(MCU MATCHES "STM32F4"
   OR MCU MATCHES "STM32G4"
   OR MCU MATCHES "STM32MP15"
   )
  target_sources(FreeRTOS PRIVATE Source/portable/GCC/ARM_CM4F/port.c)
  target_include_directories(FreeRTOS PUBLIC Source/portable/GCC/ARM_CM4F)
  set_source_files_properties(Source/portable/GCC/ARM_CM4F/port.c PROPERTIES COMPILE_OPTIONS -fomit-frame-pointer)
elseif(MCU MATCHES "STM32G0" OR MCU MATCHES "STM32C0")
  target_sources(FreeRTOS PRIVATE Source/portable/GCC/ARM_CM0/port.c)
  target_include_directories(FreeRTOS PUBLIC Source/portable/GCC/ARM_CM0)
  set_source_files_properties(Source/portable/GCC/ARM_CM0/port.c PROPERTIES COMPILE_OPTIONS -fomit-frame-pointer)
elseif(MCU MATCHES "STM32H5" OR MCU MATCHES "STM32MP2")
  target_include_directories(FreeRTOS PUBLIC Source/portable/GCC/ARM_CM33_NTZ/non_secure)
  target_sources(FreeRTOS PRIVATE
    Source/portable/GCC/ARM_CM33_NTZ/non_secure/port.c
    Source/portable/GCC/ARM_CM33_NTZ/non_secure/portasm.c
    Source/portable/GCC/ARM_CM33_NTZ/non_secure/mpu_wrappers_v2_asm.c
    Source/portable/Common/mpu_wrappers_v2.c
    )
  set_source_files_properties(
    Source/portable/GCC/ARM_CM33_NTZ/non_secure/port.c
    Source/portable/GCC/ARM_CM33_NTZ/non_secure/portasm.c
    Source/portable/GCC/ARM_CM33_NTZ/non_secure/mpu_wrappers_v2_asm.c
    PROPERTIES COMPILE_OPTIONS -fomit-frame-pointer
    )
else()
  message(FATAL_ERROR "Unknown HW platform of mcu \"${MCU}\"")
endif()

# Can't compile with LTO, there are several problems especially when comiling with MPU
set_property(TARGET FreeRTOS PROPERTY INTERPROCEDURAL_OPTIMIZATION OFF)

add_library(cmsis_rtos Source/CMSIS_RTOS/cmsis_os.c)
target_include_directories(cmsis_rtos PUBLIC Source/CMSIS_RTOS)
target_link_libraries(cmsis_rtos PRIVATE FreeRTOS)


add_library(FreeRTOS::CMSIS ALIAS cmsis_rtos)

target_link_libraries(FreeRTOS PUBLIC FreeRTOS_Config)

add_library(FreeRTOS::FreeRTOS ALIAS FreeRTOS)

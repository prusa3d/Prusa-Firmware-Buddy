add_library(CMSIS_common INTERFACE)
target_include_directories(CMSIS_common INTERFACE Include)

add_library(STM32F4xx_CMSIS INTERFACE)
target_include_directories(STM32F4xx_CMSIS INTERFACE Device/ST/STM32F4xx/Include)
target_link_libraries(STM32F4xx_CMSIS INTERFACE CMSIS_common)
add_library(STM32F4xx::CMSIS ALIAS STM32F4xx_CMSIS)

add_library(STM32G0xx_CMSIS INTERFACE)
target_include_directories(STM32G0xx_CMSIS INTERFACE Include Device/ST/STM32G0xx/Include)
target_link_libraries(STM32G0xx_CMSIS INTERFACE CMSIS_common)
add_library(STM32G0xx::CMSIS ALIAS STM32G0xx_CMSIS)

add_library(STM32G4xx_CMSIS INTERFACE)
target_include_directories(STM32G4xx_CMSIS INTERFACE Include Device/ST/STM32G4xx/Include)
target_link_libraries(STM32G4xx_CMSIS INTERFACE CMSIS_common)
add_library(STM32G4xx::CMSIS ALIAS STM32G4xx_CMSIS)

add_library(STM32MP15x_CMSIS INTERFACE)
target_include_directories(STM32MP15x_CMSIS INTERFACE Include Device/ST/STM32MP1xx/Include)
target_link_libraries(STM32MP15x_CMSIS INTERFACE CMSIS_common)
add_library(STM32MP15x::CMSIS ALIAS STM32MP15x_CMSIS)

add_library(STM32H5xx_CMSIS INTERFACE)
target_include_directories(STM32H5xx_CMSIS INTERFACE Include Device/ST/STM32H5xx/Include)
target_link_libraries(STM32H5xx_CMSIS INTERFACE CMSIS_common)
add_library(STM32H5xx::CMSIS ALIAS STM32H5xx_CMSIS)

add_library(STM32C0xx_CMSIS INTERFACE)
target_include_directories(STM32C0xx_CMSIS INTERFACE Include Device/ST/STM32C0xx/Include)
target_link_libraries(STM32C0xx_CMSIS INTERFACE CMSIS_common)
add_library(STM32C0xx::CMSIS ALIAS STM32C0xx_CMSIS)

add_library(STM32MP2xx_CMSIS INTERFACE)
target_include_directories(STM32MP2xx_CMSIS INTERFACE Include Device/ST/STM32MP2xx/Include)
target_link_libraries(STM32MP2xx_CMSIS INTERFACE CMSIS_common)
add_library(STM32MP2xx::CMSIS ALIAS STM32MP2xx_CMSIS)

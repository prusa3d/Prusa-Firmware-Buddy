add_library(CMSIS_G4 INTERFACE)

target_include_directories(CMSIS_G4 INTERFACE Include ../CMSIS/Include)

add_library(STM32G4::CMSIS ALIAS CMSIS_G4)

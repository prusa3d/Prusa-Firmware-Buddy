add_library(
  STM32MP2_resource_manager
  STM32MP2xx_ResourcesManager/res_mgr.c
)


target_include_directories(STM32MP2_resource_manager PUBLIC STM32MP2xx_ResourcesManager)
target_link_libraries(STM32MP2_resource_manager PUBLIC STM32MP2::HAL)
add_library(STM32MP2xx::RESOURCE_MANAGER ALIAS STM32MP2_resource_manager)

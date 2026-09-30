add_library(
  STM32MP1_HAL
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_adc_ex.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_adc.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_cortex.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_dma_ex.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_dma.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_fdcan.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_exti.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_gpio.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_hsem.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_ipcc.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_mdma.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_pwr_ex.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_pwr.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_rcc_ex.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_rcc.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_spi.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_tim_ex.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_tim.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_wwdg.c
  STM32MP1xx_HAL_Driver/Src/stm32mp1xx_hal_dac.c
  )

set_target_properties(STM32MP1_HAL PROPERTIES INTERPROCEDURAL_OPTIMIZATION no)
target_include_directories(STM32MP1_HAL PUBLIC STM32MP1xx_HAL_Driver/Inc)
target_include_directories(STM32MP1_HAL PUBLIC STM32MP1xx_HAL_Driver/Inc/Legacy)
target_link_libraries(STM32MP1_HAL PUBLIC STM32MP15x::CMSIS STM32MP15_HAL_Config)

add_library(STM32MP15::HAL ALIAS STM32MP1_HAL)

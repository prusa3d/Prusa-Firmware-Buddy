add_library(
  STM32MP2_HAL
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_adc_ex.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_adc.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_cortex.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_dma_ex.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_dma.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_fdcan.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_exti.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_gpio.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_hsem.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_ipcc.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_pwr_ex.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_pwr.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_rcc_ex.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_rcc.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_spi.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_tim_ex.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_tim.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_wwdg.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_icache.c
  STM32MP2xx_HAL_Driver/Src/stm32mp2xx_hal_dcache.c
  )

set_target_properties(STM32MP2_HAL PROPERTIES INTERPROCEDURAL_OPTIMIZATION no)
target_include_directories(STM32MP2_HAL PUBLIC STM32MP2xx_HAL_Driver/Inc)
target_include_directories(STM32MP2_HAL PUBLIC STM32MP2xx_HAL_Driver/Inc/Legacy)
target_link_libraries(STM32MP2_HAL PUBLIC STM32MP2xx::CMSIS STM32MP2_HAL_Config)

add_library(STM32MP2::HAL ALIAS STM32MP2_HAL)

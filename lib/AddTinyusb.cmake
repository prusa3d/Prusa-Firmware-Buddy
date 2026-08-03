if(NOT TARGET tinyusb_dependencies)
  message(FATAL_ERROR "Target tinyusb_dependencies does not exist.")
endif()

add_library(
  tinyusb tinyusb/src/class/cdc/cdc_host.c tinyusb/src/common/tusb_fifo.c tinyusb/src/tusb.c
  )

target_include_directories(tinyusb PUBLIC tinyusb/src)

if(BOARD IN_LIST BUDDY_BOARDS)
  # Main firmware: USB device mode (STM32F4 DWC2)
  target_sources(
    tinyusb
    PRIVATE tinyusb/src/class/cdc/cdc_device.c tinyusb/src/device/usbd.c
            tinyusb/src/portable/synopsys/dwc2/dcd_dwc2.c
            tinyusb/src/portable/synopsys/dwc2/dwc2_common.c
    )
  target_link_libraries(tinyusb PUBLIC STM32F4::HAL)
elseif(BOARD STREQUAL "XBUDDY_EXTENSION")
  # xbuddy_extension: USB host mode (CP210x UART bridge via STM32H5 FSDEV)
  target_sources(
    tinyusb
    PRIVATE tinyusb/src/host/hub.c tinyusb/src/host/usbh.c
            tinyusb/src/portable/st/stm32_fsdev/fsdev_common.c
            tinyusb/src/portable/st/stm32_fsdev/hcd_stm32_fsdev.c
    )
  target_include_directories(tinyusb PUBLIC tinyusb/src/portable/st/stm32_fsdev)
  target_link_libraries(tinyusb PUBLIC STM32H5::HAL)
endif()

target_link_libraries(tinyusb PUBLIC tinyusb_dependencies)

add_library(tinyusb::tinyusb ALIAS tinyusb)

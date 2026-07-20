/// @file
#include "hal_usb.hpp"
#include "tusb.h"
#include "usb.hpp"
#include "camera.hpp"

#include <stm32h5xx_hal.h>

void hal::usb::init() {
    constexpr GPIO_InitTypeDef GPIO_InitStruct {
        .Pin = GPIO_PIN_2,
        .Mode = GPIO_MODE_OUTPUT_PP,
        .Pull = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
        .Alternate = 0,
    };
    HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

    {
        RCC_PeriphCLKInitTypeDef PeriphClkInitStruct {};
        PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_USB;
        PeriphClkInitStruct.UsbClockSelection = RCC_USBCLKSOURCE_PLL1Q;
        if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK) {
            abort();
        }
    }
    __HAL_RCC_USB_CLK_ENABLE();

    GPIO_InitTypeDef GPIO_InitStruct_USB {};
    GPIO_InitStruct_USB.Pin = GPIO_PIN_11 | GPIO_PIN_12;
    GPIO_InitStruct_USB.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct_USB.Pull = GPIO_NOPULL;
    GPIO_InitStruct_USB.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct_USB);

    HAL_NVIC_SetPriority(USB_DRD_FS_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USB_DRD_FS_IRQn);
}

void hal::usb::power_pin_set(bool enabled) {
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2, enabled ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

extern "C" void USB_DRD_FS_IRQHandler(void) {
    tuh_int_handler(0, true);
}

extern "C" uint32_t tusb_time_millis_api(void) {
    return HAL_GetTick();
}

// TinyUSB CDC host callbacks
extern "C" void tuh_cdc_mount_cb(uint8_t idx) {
    uint16_t vid = 0, pid = 0;
    tuh_itf_info_t info {};
    if (!tuh_cdc_itf_get_info(idx, &info)) {
        return;
    }
    if (!tuh_vid_pid_get(info.daddr, &vid, &pid)) {
        return;
    }

    usb::UsbRegistry::instance().device_mounted(idx, vid, pid);

    // Line coding 115200 comes from CFG_TUH_CDC_LINE_CODING_ON_ENUM.
    // tuh_cdc_set_baudrate() here HardFaults (TinyUSB re-entrancy during mount).
    if (usb::is_camera(vid, pid)) {
        camera::CameraModbus::instance().camera_start_booting(idx);
    }
}

extern "C" void tuh_cdc_umount_cb(uint8_t idx) {
    usb::UsbRegistry::instance().device_unmounted(idx);
    camera::CameraModbus::instance().camera_disconnected(idx);
}

extern "C" void tuh_cdc_rx_cb(uint8_t idx) {
    camera::CameraModbus::instance().process_usb_rx(idx);
}

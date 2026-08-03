#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

//--------------------------------------------------------------------
// Common Configuration
//--------------------------------------------------------------------

#define CFG_TUSB_MCU OPT_MCU_STM32H5

// RHPort0 = Host mode
#define CFG_TUSB_RHPORT0_MODE OPT_MODE_HOST

#define CFG_TUSB_OS    OPT_OS_FREERTOS
#define CFG_TUSB_DEBUG 0

#ifndef CFG_TUH_MEM_SECTION
    #define CFG_TUH_MEM_SECTION
#endif

#ifndef CFG_TUH_MEM_ALIGN
    #define CFG_TUH_MEM_ALIGN __attribute__((aligned(4)))
#endif

//--------------------------------------------------------------------
// Host Configuration
//--------------------------------------------------------------------

#define CFG_TUH_ENABLED   1
#define CFG_TUH_MAX_SPEED OPT_MODE_FULL_SPEED

// RHPort number used for host
#define BOARD_TUH_RHPORT 0

// Size of buffer to hold descriptors and other data used for enumeration
#define CFG_TUH_ENUMERATION_BUFSIZE 256 // default 256

// Max number of devices supported (excluding hub)
#define CFG_TUH_DEVICE_MAX 1

//--------------------------------------------------------------------
// Host Class Drivers
//--------------------------------------------------------------------

// Hub support (set to 0 if you connect CP210x directly without a hub)
#define CFG_TUH_HUB 0

// CDC Host - needed for CP210x
#define CFG_TUH_CDC 1

// CP210x serial bridge support
#define CFG_TUH_CDC_CP210X 1

// Disable other serial chip drivers (set to 1 if needed)
#define CFG_TUH_CDC_FTDI   0
#define CFG_TUH_CDC_CH34X  1
#define CFG_TUH_CDC_PL2303 0

// Disable HID, MSC, Vendor
#define CFG_TUH_HID    0
#define CFG_TUH_MSC    0
#define CFG_TUH_VENDOR 0

//--------------------------------------------------------------------
// CDC Configuration
//--------------------------------------------------------------------

// CDC RX/TX FIFO buffer sizes
#define CFG_TUH_CDC_RX_BUFSIZE TUH_EPSIZE_BULK_MAX
#define CFG_TUH_CDC_TX_BUFSIZE TUH_EPSIZE_BULK_MAX

// Set Line Coding on enumeration: 115200 baud, 1 stop bit, no parity, 8 data bits
#define CFG_TUH_CDC_LINE_CODING_ON_ENUM \
    { 115200, CDC_LINE_CODING_STOP_BITS_1, CDC_LINE_CODING_PARITY_NONE, 8 }

#ifdef __cplusplus
}
#endif

#endif /* TUSB_CONFIG_H_ */

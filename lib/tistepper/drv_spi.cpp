#include "drv_spi.hpp"
#include <cassert>
#include <bsod.h>

extern int HAL_SPI_Initialized; // Defined in Marlin

namespace driver::tistepper {

DrvSPI::DrvSPI(SPI_HandleTypeDef *SPI)
    : _SPI(SPI) {}

uint16_t DrvSPI::transfer16(uint16_t _data) {
    assert(HAL_SPI_Initialized);

    /**
     * @brief Timeout for the SPI exchange [ms].
     * @note This SPI exchange should take at most 3 us, so we are not using DMA.
     * @note SPI should not get stuck, but this thread can be blocked by something else.
     * We use ridiculously high timeout just to be sure.
     * Make sure that this is less than watchdog period (0.17 s on MP2, 3.9 s on H5 puppies).
     */
    static constexpr uint32_t SPI_TRANSFER_TIMEOUT = 100;

    uint16_t read = 0;
    if (HAL_SPI_TransmitReceive(_SPI, (uint8_t *)&_data, (uint8_t *)&read, 1, SPI_TRANSFER_TIMEOUT) != HAL_OK) {
        bsod("SPI transfer error");
    }

    return read;
}

} // namespace driver::tistepper

#pragma once
#include <device/hal.h>

namespace driver::tistepper {

/**
 * @brief Minimal interface class required by tistepper library to communicate with the driver.
 * The SPI configuration and CS handling is entirely performed outside of this class and is tightly
 * tied to other parts of the main "Marlin" firmware, which is where it is currently implemented.
 */
class DrvSPI {
public:
    DrvSPI(SPI_HandleTypeDef *SPI);
    uint16_t transfer16(uint16_t _data);

private:
    SPI_HandleTypeDef *_SPI;
};

} // namespace driver::tistepper

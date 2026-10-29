#pragma once

#include <cstdint>
#include <stm32g0xx_hal.h>

namespace hal {

/// One GPIO, with its active level baked in so callers say what they mean rather than what the silicon does.
///
/// This board needs that: the fan PWM stage inverts, the fault line is active low, and the heater enable is active
/// high. Spelling those out here keeps the polarity in one place instead of at every call site.
class GPIOPin final {
public:
    enum class Active { high,
        low };

    constexpr GPIOPin(GPIO_TypeDef *port, uint16_t pin, Active active = Active::high)
        : port_(port)
        , pin_(pin)
        , active_(active) {}

    /// Configure as a push-pull output, parked inactive. Safe to call before anything else uses the pin.
    void setup_output() const {
        write(false);
        GPIO_InitTypeDef init {};
        init.Pin = pin_;
        init.Mode = GPIO_MODE_OUTPUT_PP;
        init.Pull = GPIO_NOPULL;
        init.Speed = GPIO_SPEED_FREQ_LOW;
        HAL_GPIO_Init(port_, &init);
        write(false);
    }

    void setup_input(uint32_t pull = GPIO_NOPULL) const {
        GPIO_InitTypeDef init {};
        init.Pin = pin_;
        init.Mode = GPIO_MODE_INPUT;
        init.Pull = pull;
        HAL_GPIO_Init(port_, &init);
    }

    void write(bool active) const {
        const bool high = (active_ == Active::high) ? active : !active;
        HAL_GPIO_WritePin(port_, pin_, high ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }

    [[nodiscard]] bool read() const {
        const bool high = HAL_GPIO_ReadPin(port_, pin_) == GPIO_PIN_SET;
        return (active_ == Active::high) ? high : !high;
    }

    [[nodiscard]] constexpr bool operator==(const GPIOPin &) const = default;

private:
    GPIO_TypeDef *port_;
    uint16_t pin_;
    Active active_;
};

} // namespace hal

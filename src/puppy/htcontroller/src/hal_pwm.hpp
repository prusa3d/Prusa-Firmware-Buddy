#pragma once

#include <cstdint>
#include <stm32g0xx_hal.h>

namespace hal {

/// One PWM channel, addressed in per-mille so no float enters the control path -- this M0+ has no FPU, and every
/// float operation would be a library call.
///
/// The channel's active polarity is a construction parameter because it is a property of the stage being driven, not
/// of the caller: this board's fan outputs go through an open-drain pull-down, so a commanded per-mille only equals
/// the fan's real duty when the channel drives low-while-counting.
class PwmOutput final {
public:
    constexpr PwmOutput(TIM_HandleTypeDef *timer, uint32_t channel, GPIO_TypeDef *port, uint16_t pin, uint8_t af,
        uint32_t polarity)
        : timer_(timer)
        , channel_(channel)
        , port_(port)
        , pin_(pin)
        , af_(af)
        , polarity_(polarity) {}

    /// Parks the pin at the channel's inactive level as a plain output FIRST, then hands it to the timer. Otherwise it
    /// floats between reset and timer configuration -- and on a fan channel floating means the external pull-up wins
    /// and the fan runs flat out before anything asked it to.
    void setup() {
        configure();
        start();
    }

    /// The two halves of setup(), for a timer whose configuration is locked in between: the channel is configured
    /// (mode, polarity, preload) by configure(), the output and the counter are enabled by start().
    void configure();
    void start();

    void set(uint16_t permille);
    [[nodiscard]] uint16_t get() const { return permille_; }

    /// Same timer, channel, pin and polarity. The duty is state, not a binding.
    [[nodiscard]] constexpr bool same_channel(const PwmOutput &other) const {
        return timer_ == other.timer_ && channel_ == other.channel_ && port_ == other.port_ && pin_ == other.pin_
            && af_ == other.af_ && polarity_ == other.polarity_;
    }

private:
    TIM_HandleTypeDef *timer_;
    uint32_t channel_;
    GPIO_TypeDef *port_;
    uint16_t pin_;
    uint8_t af_;
    uint32_t polarity_;
    uint16_t permille_ { 0 };
};

} // namespace hal

/// @file
#include "print_fan.hpp"

#include "hal.hpp"

#include <fanctl/CFanCtl3WireDynamic.hpp>

namespace print_fan {

namespace {
    /// Kick-starts the fan again after a stall, low duty doesn't restart it.
    /// A fan that keeps stalling stays in error_running, so the printer reports it.
    class PrintFan final : public CFanCtl3WireDynamic {
    public:
        using CFanCtl3WireDynamic::CFanCtl3WireDynamic;

        void tick() override {
            CFanCtl3WireDynamic::tick();

            if (m_State == running) {
                if (running_ms < kicks_reset_ms) {
                    running_ms++;
                } else {
                    kicks = 0;
                }
            } else {
                running_ms = 0;
            }
            if (m_State == idle) {
                kicks = 0;
            }

            if (m_State == error_running && !selftest_mode && kicks < max_kicks) {
                kicks++;
                m_State = starting;
                m_Edges = 0;
                m_Ticks = 0;
            }
        }

    private:
        static constexpr uint8_t max_kicks = 3;
        static constexpr uint16_t kicks_reset_ms = 10'000;

        uint8_t kicks = 0;
        uint16_t running_ms = 0;
    };

    // Same fan and settings as the Core One print fan on the xBuddy
    PrintFan print_fan {
        hal::print_fan_gpio::set_power,
        hal::print_fan_gpio::read_tacho,
        {
            .min_pwm = 10,
            .max_pwm = 50,
            .min_rpm = 150,
            .max_rpm = 10000,
            .thr_pwm = 20,
            .autofan = is_autofan_t::no,
            .skip_tacho = skip_tacho_t::no,
            .min_pwm_to_measure_rpm = 0,
            .has_inverted_pwm = false,
        },
    };
} // namespace

CFanCtlCommon &instance() {
    return print_fan;
}

} // namespace print_fan

/// @file
#pragma once

#include <gui/pseudo_screen_callback.hpp>

class ScreenPrintReadiness final : public PseudoScreenCallback {
public:
    ScreenPrintReadiness();

    /// To be asked after the start-up has found the hardware: the enabled tools and a chamber heater decide which
    /// selftests are required
    [[nodiscard]] static bool should_show();
};

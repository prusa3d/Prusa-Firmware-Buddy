#pragma once

#include <WindowMenuSpin.hpp>

#include <option/has_htcontroller.h>

static_assert(HAS_HTCONTROLLER());

/// Manual control of the chamber heater fans, Auto leaves them to the heater controller.
/// Hidden when no heater controller is connected.
class MI_HTCONTROLLER_HEATER_FAN : public WiSpin {
    constexpr static const char *label = N_("Chamber Heater Fan Speed");

public:
    MI_HTCONTROLLER_HEATER_FAN();
    void OnClick() override;
};

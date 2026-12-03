/// @file
#pragma once

#include "WindowMenuItems.hpp"

#include <WindowMenuInfo.hpp>
#include <tool_index.hpp>

/// Turns the calibration of the pressure advance before a print on and off
class MI_PRESSURE_ADVANCE_CALIBRATION : public WI_ICON_SWITCH_OFF_ON_t {
public:
    MI_PRESSURE_ADVANCE_CALIBRATION();
    void OnChange(size_t) final;
};

/// Shows the pressure advance the calibration has come up with for a tool, if it has
class MI_CALIBRATED_PRESSURE_ADVANCE : public WiInfo<8> {
public:
    explicit MI_CALIBRATED_PRESSURE_ADVANCE(PhysicalToolIndex tool);

protected:
    void Loop() override;

private:
    void update();

    const PhysicalToolIndex tool_;
    PhysicalToolIndex::DisplayNameParams label_params_;
};

/// Opens the list of the calibrated pressure advance of each tool
class MI_CALIBRATED_PRESSURE_ADVANCES : public IWindowMenuItem {
public:
    MI_CALIBRATED_PRESSURE_ADVANCES();

protected:
    explicit MI_CALIBRATED_PRESSURE_ADVANCES(is_hidden_t hidden);

    void click(IWindowMenu &window_menu) override;
};

/// The same, hidden if the calibration is off and has not come up with anything by the time the
/// menu opens. An item cannot show up or go away in an open menu, so this is not for the menu
/// the calibration is turned on and off in.
class MI_CALIBRATED_PRESSURE_ADVANCES_IF_ANY : public MI_CALIBRATED_PRESSURE_ADVANCES {
public:
    MI_CALIBRATED_PRESSURE_ADVANCES_IF_ANY();
};

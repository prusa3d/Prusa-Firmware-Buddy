#pragma once

#include <WindowMenuSwitch.hpp>
#include <option/has_modular_bed.h>

static_assert(HAS_MODULAR_BED());

/// Auto heats only the print area, unless the heated chamber needs the entire bed.
/// Always heats the entire bed.
class MI_HEAT_ENTIRE_BED final : public MenuItemSwitch {
public:
    MI_HEAT_ENTIRE_BED();

protected:
    bool on_item_selected(const OnItemSelectedArgs &args) override;
};

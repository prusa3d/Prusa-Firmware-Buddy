#include "screen_menu_modular_bed.hpp"

#include <config_store/store_instance.hpp>
#include <i18n.h>

namespace {

constexpr const char *heat_entire_bed_items[] = {
    N_("Auto"),
    N_("Always"),
};

} // namespace

MI_HEAT_ENTIRE_BED::MI_HEAT_ENTIRE_BED()
    : MenuItemSwitch {
        _("Heat Entire Bed"),
        heat_entire_bed_items,
        config_store().heat_entire_bed.get(),
    } {}

bool MI_HEAT_ENTIRE_BED::on_item_selected(const OnItemSelectedArgs &args) {
    config_store().heat_entire_bed.set(args.new_index != 0);
    return true;
}

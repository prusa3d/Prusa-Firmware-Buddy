#include "menu_items_pressure_advance_calibration.hpp"

#include <ScreenHandler.hpp>
#include <config_store/store_instance.hpp>
#include <feature/pressure_advance_calibration/pressure_advance_calibration.hpp>
#include <gui/screen/screen_menu_virtual.hpp>
#include <utils/string_builder.hpp>

MI_PRESSURE_ADVANCE_CALIBRATION::MI_PRESSURE_ADVANCE_CALIBRATION()
    : WI_ICON_SWITCH_OFF_ON_t(config_store().pressure_advance_calibration.get(), _("Auto Pressure Advance")) {}

void MI_PRESSURE_ADVANCE_CALIBRATION::OnChange(size_t) {
    config_store().pressure_advance_calibration.set(value());
}

MI_CALIBRATED_PRESSURE_ADVANCE::MI_CALIBRATED_PRESSURE_ADVANCE(PhysicalToolIndex tool)
    : WiInfo(string_view_utf8 {})
    , tool_(tool) {
    SetLabel(tool_.display_name(label_params_));
    update();
}

void MI_CALIBRATED_PRESSURE_ADVANCE::Loop() {
    WiInfo::Loop();
    update();
}

void MI_CALIBRATED_PRESSURE_ADVANCE::update() {
    ArrayStringBuilder<GetInfoLen()> value;
    if (const auto pressure_advance = pressure_advance_calibration::result(tool_)) {
        value.append_printf("%.3f", static_cast<double>(*pressure_advance));
    } else {
        value.append_string("-");
    }
    ChangeInformation(value.str());
}

namespace {

constexpr screen_menu_virtual::Configuration calibrated_pressure_advances_menu_config {
    .item_count = [] -> int { return PhysicalToolIndex::enabled_range_size() + 1; }, // + MI_RETURN
    .item_constructor = [](WindowMenuVirtual::ItemVariant &variant, int index) {
        if (index == 0) {
            variant.emplace<MI_RETURN>();
        } else {
            variant.emplace<MI_CALIBRATED_PRESSURE_ADVANCE>(PhysicalToolIndex::from_raw(index - 1));
        } },
    .title = N_("MEASURED PRESSURE ADVANCE"),
};

bool has_any_result() {
    for (const PhysicalToolIndex tool : PhysicalToolIndex::all()) {
        if (pressure_advance_calibration::result(tool)) {
            return true;
        }
    }
    return false;
}

} // namespace

MI_CALIBRATED_PRESSURE_ADVANCES::MI_CALIBRATED_PRESSURE_ADVANCES()
    : MI_CALIBRATED_PRESSURE_ADVANCES(is_hidden_t::no) {}

MI_CALIBRATED_PRESSURE_ADVANCES::MI_CALIBRATED_PRESSURE_ADVANCES(is_hidden_t hidden)
    : IWindowMenuItem(_("Measured Pressure Advance"), nullptr, is_enabled_t::yes, hidden) {
    set_show_expand_icon();
}

MI_CALIBRATED_PRESSURE_ADVANCES_IF_ANY::MI_CALIBRATED_PRESSURE_ADVANCES_IF_ANY()
    : MI_CALIBRATED_PRESSURE_ADVANCES(config_store().pressure_advance_calibration.get() || has_any_result() ? is_hidden_t::no : is_hidden_t::yes) {}

void MI_CALIBRATED_PRESSURE_ADVANCES::click(IWindowMenu & /*window_menu*/) {
    Screens::Access()->Open(ScreenFactory::ScreenWithArg<ScreenMenuVirtual>(&calibrated_pressure_advances_menu_config));
}

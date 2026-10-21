
#include "screen_menu_filament_changeall.hpp"

#include <algorithm>
#include <algorithm_extensions.hpp>

#include <ScreenHandler.hpp>
#include <img_resources.hpp>
#include <marlin_client.hpp>
#include <option/has_mmu2.h>
#include <config_store/store_instance.hpp>
#include <utils/string_builder.hpp>
#include <algorithm_extensions.hpp>
#include <filament_list.hpp>
#include <option/has_toolchanger.h>
#include <bsod/bsod.h>
#include <gui/menu_item/menu_item_color.hpp>

using namespace multi_filament_change;

MI_ActionSelect::MI_ActionSelect(uint8_t tool_ix)
    : MenuItemSelectMenu({})
    , tool_filter_ { VirtualToolIndex::from_raw(tool_ix) } {
    const auto tool = VirtualToolIndex::from_raw(tool_ix);
    has_filament_loaded = (config_store().get_filament_type(tool) != FilamentType::none);
    set_is_hidden(!tool.is_enabled());
    SetLabel(tool.display_name(label_params));

    // Emit on_item_selected even when selecting the same item
    // the user might want to change to a different color
    deduplicate_on_item_selected_ = false;
}

MI_ActionSelect::MI_ActionSelect(SetAllToMode)
    : MenuItemSelectMenu(_("Set All To"))
    , tool_filter_ { AllTools {} } {
    set_behavior(Behavior::select_only);

    // Necessary to generate filament list
    set_config({});
}

void MI_ActionSelect::set_config(const ConfigItem &set) {
    const GenerateFilamentListConfig gen_cfg {
        // target filament is always present at position 0,
        // even if hidden or incompatible
        // removing the previously-selected value would silently change the menu's current selection.
        .enforce_first_item = set.new_filament,
        // compatible_with_tool: hide filaments the tool's hotend cannot reach (e.g. PPS on standard hotend).
        .compatible_with_tool = stdext::to_variant(tool_filter_),
    };
    generate_filament_list(filament_list, gen_cfg);

    index_mapping.set_section_size<Action::change>(filament_list.size());

    color = set.color;
    set_current_item([&] -> size_t {
        switch (set.action) {
        case Action::keep:
            return index_mapping.to_index<Action::keep>();

        case Action::unload:
            return index_mapping.to_index<Action::unload>();

        case Action::change:
            return index_mapping.to_index<Action::change>(stdext::index_of(filament_list, set.new_filament));
        }

        std::abort();
    }());
}

ConfigItem MI_ActionSelect::config(int item_index) const {
    const auto mapping = index_mapping.from_index(item_index);
    return ConfigItem {
        .action = mapping.item,
        .new_filament = (mapping.item == Action::change) ? filament_list[mapping.pos_in_section] : FilamentType::none,
        .color = color
    };
}

int MI_ActionSelect::item_count() const {
    return index_mapping.total_item_count();
}

string_view_utf8 MI_ActionSelect::build_item_text(int index, StringViewUtf8ParamBase &params) const {
    const auto mapping = index_mapping.from_index(index);
    switch (mapping.item) {

    case Action::keep:
        return _("Don't change");

    case Action::unload:
        return _("Unload");

    case Action::change: {
        const auto fmt = has_filament_loaded ? N_("Change to %s") : N_("Load %s");
        return _(fmt).formatted(params, filament_list[mapping.pos_in_section].parameters().name.data());
    }
    }

    bsod_unreachable();
}

bool MI_ActionSelect::on_item_selected(const OnItemSelectedArgs &args) {
    const auto new_config_item = this->config(args.new_index);

    if (std::holds_alternative<AllTools>(tool_filter_)) {
        auto &menu = static_cast<MenuMultiFilamentChange &>(args.menu);
        auto new_config = menu.configuration();

        // Skip reminders here, show them only on the final screen confirmation
        if (!new_config_item.gui_confirm_incompatibilities(AllTools {}, Response::Cancel, buddy::compatibility_checks::CompatibilityLevel::compatible_with_reminder)) {
            return false;
        }

        for (auto tool : VirtualToolIndex::all().skip_all_disabled()) {
            auto &config_item = new_config.items[tool];

            // Don't set to unload tools that are already unloaded
            if (new_config_item.action == Action::unload && !FilamentType::for_tool(tool)) {
                config_item.action = Action::keep;
                continue;
            }

            // Keep the color
            const auto orig_color = config_item.color;
            config_item = new_config_item;
            config_item.color = orig_color;
        }

        menu.set_configuration(new_config);
        item_picked_ = true;

        // Just let current_item to be updated by the parent, will be picked up by the owning menu
        return true;
    }

    // Skip reminders here, show them only on the final screen confirmation
    if (args.old_index != args.new_index
        && !new_config_item.gui_confirm_incompatibilities(std::get<VirtualToolIndex>(tool_filter_), Response::Cancel, buddy::compatibility_checks::CompatibilityLevel::compatible_with_reminder) //
    ) {
        return false;
    }

    if (new_config_item.action == Action::change && config_store().should_load_ask_for_filament_color()) {
        const auto prev_focus = args.menu.focused_item_index();

        auto new_color = MenuItemColor::color_prompt_dialog(_("FILAMENT COLOR"), color);

        // Opening a dialog with a menu screws up focus for the current menu - we need to restore it
        args.menu.move_focus_to_index(prev_focus);

        if (!new_color.has_value()) {
            // User cancelled the selection -> don't even change the action
            return false;
        }

        color = *new_color;
    }

    // Just let current_item to be updated by the parent, will be picked up by the owning menu
    return true;
}

MI_ApplyChanges::MI_ApplyChanges()
    : IWindowMenuItem(_("Carry Out the Changes"), &img::arrow_right_10x16, is_enabled_t::yes, is_hidden_t::no) {}

void MI_ApplyChanges::click(IWindowMenu &menu) {
    menu.WindowEvent(&menu, GUI_event_t::CHILD_CLICK, nullptr);
}

MenuMultiFilamentChange::MenuMultiFilamentChange(window_t *parent, const Rect16 &rect)
    : WindowMenu(parent, rect) {
    BindContainer(container);
}

MultiFilamentChangeConfig MenuMultiFilamentChange::configuration() const {
    return [&]<size_t... ix>(std::index_sequence<ix...>) {
        return MultiFilamentChangeConfig {
            .items { ConfigItem { container.Item<WithConstructorArgs<MI_ActionSelect, ix>>().config() }... },
        };
    }(std::make_index_sequence<VirtualToolIndex::count>());
}

void MenuMultiFilamentChange::set_configuration(const MultiFilamentChangeConfig &set) {
    // Set the correct indexes for the actions
    stdext::visit_sequence<VirtualToolIndex::count>([&]<size_t ix>() {
        container.Item<WithConstructorArgs<MI_ActionSelect, ix>>().set_config(set.items[VirtualToolIndex::from_raw(ix)]);
    });
}

void MenuMultiFilamentChange::windowEvent(window_t *sender, GUI_event_t event, void *param) {
    switch (event) {

    case GUI_event_t::LOOP: {
        if (set_all_to_picker_pending_) {
            set_all_to_picker_pending_ = false;

            // Blocks until the user picks an item or cancels the dialog
            auto &set_all_to = container.Item<WithConstructorArgs<MI_ActionSelect, MI_ActionSelect::SetAllToMode {}>>();
            set_all_to.Click(*this);

            if (!set_all_to.take_item_picked()) {
                // Cancelled - return to the parent menu
                Screens::Access()->close_screen();
                return;
            }

            // Focus apply-changes so that the selection can be confirmed right away.
            // "Don't change" leaves nothing to apply, the user picks individual tools next.
            const auto config = configuration();
            if (std::ranges::any_of(config.items, [](const ConfigItem &item) { return item.action != Action::keep; })) {
                move_focus_to_index(container.GetVisibleIndex(container.Item<MI_ApplyChanges>()));
            }
        }
        break;
    }

    case GUI_event_t::CHILD_CLICK: {
        if (carry_out_changes()) {
            Screens::Access()->close_screen();
        }
        return;
    }

    case GUI_event_t::MEDIA: {
        const MediaState_t media_state = MediaState_t(reinterpret_cast<int>(param));
        if (media_state == MediaState_t::removed) {
            // USB was removed
            if (close_screen_on_media_disconnect_) {
                Screens::Access()->close_screen();
                return;
            }
        }
        break;
    }

    default:
        break;
    }

    WindowMenu::windowEvent(sender, event, param);
}

bool MenuMultiFilamentChange::carry_out_changes() {
    // Note: This potentially duplicates warnings raised by manually changing the items
    // But the config could have been pre-filled, so better to sometimes warn twice than sometimes not at all
    const auto config = configuration();
    if (!config.gui_confirm_incompatibilities(Response::Cancel)) {
        return false;
    }

    ArrayStringBuilder<MAX_CMD_SIZE> sb;
    config.to_gcode(sb);
    marlin_client::gcode(sb.str());
    return true;
}

static constexpr const char *header_text = HAS_MMU2() ? N_("FILAMENT CHANGE") : N_("MULTITOOL FILAMENT CHANGE");

ScreenChangeAllFilaments::ScreenChangeAllFilaments()
    : ScreenMenuBase(nullptr, _(header_text), EFooter::On) //
{
    EnableLongHoldScreenAction();
    Screens::Access()->DisableMenuTimeout();
    menu.menu.set_configuration({});
}

ScreenChangeAllFilaments::ScreenChangeAllFilaments(SetupForPrint)
    : ScreenChangeAllFilaments {} {
    menu.menu.set_configuration(multi_filament_change::Config::from_current_print_setup());
    menu.menu.close_screen_on_media_disconnect_ = true;
}

ScreenChangeAllFilaments::ScreenChangeAllFilaments(SetupUnloadAll)
    : ScreenChangeAllFilaments {} {

    multi_filament_change::Config config;
    config.set_all_loaded_to_unload();
    menu.menu.set_configuration(config);

    // Preselect apply-changes, all should be clear
    menu.menu.move_focus_to_index(menu.menu.container.GetVisibleIndex(menu.menu.container.Item<MI_ApplyChanges>()));
}

ScreenChangeAllFilaments::ScreenChangeAllFilaments(SetupLoadAll)
    : ScreenChangeAllFilaments {} {
    // The picker dialog cannot be opened right away, the screen must become the captured window first
    menu.menu.set_all_to_picker_pending_ = true;
}

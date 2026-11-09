/// @file
#include <feature/wastebin_watcher/wastebin_watcher.hpp>

#include <algorithm>
#include <array>
#include <cmath>

#include <feature/wastebin_watcher/wastebin_volumes.hpp>

#include <odometer.hpp>
#include <config_store/store_instance.hpp>
#include <gcode/gcode_info.hpp>
#include <marlin_server.hpp>
#include <common/marlin_vars.hpp>
#include <warning_type.hpp>
#include <client_response.hpp>
#include <fsm/wastebin_emptying_phases.hpp>
#include <inc/MarlinConfig.h>
#include <mapi/parking.hpp>
#include <mapi/motion.hpp>
#include <mapi/feedrates/standard_feedrates.hpp>
#include <nozzle_cleaner.hpp>
#include <bsod/bsod.h>
#include <Marlin/src/module/motion.h>
#include <Marlin/src/module/temperature.h>
#include <module/planner.h>

WastebinWatcher &WastebinWatcher::instance() {
    static WastebinWatcher watcher;
    return watcher;
}

namespace {
float current_nozzle_diameter_mm() {
    const std::optional<PhysicalToolIndex> tool = PhysicalToolIndex::currently_selected_opt();
    return tool ? config_store().get_nozzle_diameter(*tool) : NAN;
}

/// Pellets a sequence leaves in the bin
float deposit(nozzle_cleaner::Sequence seq) {
    using Sequence = nozzle_cleaner::Sequence;
    switch (seq) {
    case Sequence::eject_blob:
        return wastebin_volumes::blob_relative_volume(current_nozzle_diameter_mm());
    case Sequence::purge_clean:
        // Ends with an auto retract ramming in the cleaner
        return wastebin_volumes::PURGE_RELATIVE_VOLUME + wastebin_volumes::RAMMING_RELATIVE_VOLUME;
    case Sequence::power_panic_purge:
        return wastebin_volumes::PURGE_RELATIVE_VOLUME;
    case Sequence::clean:
    case Sequence::quick_clean:
    case Sequence::deep_clean:
    case Sequence::enter_cleaner:
    case Sequence::exit_cleaner:
    case Sequence::enter_cleaner_from_inside:
        return 0.f;
    case Sequence::_cnt:
        break;
    }
    bsod_unreachable();
}
} // namespace

void WastebinWatcher::account_sequence(nozzle_cleaner::Sequence seq) {
    account(deposit(seq));
}

void WastebinWatcher::account_ramming() {
    account(wastebin_volumes::RAMMING_RELATIVE_VOLUME);
}

void WastebinWatcher::account(float pellets) {
    if (pellets == 0.f) {
        return;
    }

    Odometer_s::instance().add_wastebin_droppings(pellets);
}

void WastebinWatcher::account_toolchange() {
    ++toolchanges_this_print_;
}

void WastebinWatcher::react_if_full() {
    if (!is_full()) {
        full_handled_ = false;
        return;
    }
    // Monitoring can be disabled for this print via Ignore
    if (full_handled_ || !marlin_server::is_printing() || ignored_for_print_) {
        return;
    }
    full_handled_ = true;

    if (config_store().nozzle_cleaner_autopause_on_full.get()) {
        // Auto-pause: park + hold the print right here (we're on the marlin thread, in G12) until
        // the user answers the prompt. No asynchronous gcode injection.
        pause_to_empty(/*full=*/true);
    } else {
        // Auto-pause off: informational only (the print keeps running; the user cannot safely empty
        // the bin mid-print, so this variant has just a dismiss button, no Done/Ignore actions).
        marlin_server::set_warning(WarningType::NozzleCleanerFullInfo);
    }
}

void WastebinWatcher::pause_to_empty(bool full) {
    const std::optional<PhysicalToolIndex> tool = PhysicalToolIndex::currently_selected_opt();
    // Deliberately narrower than is_printing(): the print preview (overfill prompt) also runs
    // M1986, and there is nothing to return to there.
    const bool printing = marlin_server::is_printing_state(marlin_vars().print_state);
    const xyz_pos_t resume_pos = current_position.xyz();
    const float resume_e = current_position.e;
    // Cleaner is outside the MBL mesh; save/restore Z in the machine frame (like G750), not native.
    const float resume_machine_z = to_machine_pos(current_position).z;

    const int16_t resume_temp = tool ? Hotend::for_tool(*tool).nozzle_target_temp() : 0;

    const auto filament = FilamentType::for_current_tool_heuristic();

    // Scores over Printing and PrintPreview - all the entry points get the same screens.
    marlin_server::FSM_Holder fsm { PhaseWastebinEmptying::parking };

    if (printing && tool.has_value()) {
        // Drop the nozzle target so it doesn't cook/ooze during the (possibly long) wait; restored
        // and reheated over the cleaner before returning to the print.
        Hotend::for_tool(*tool).set_nozzle_target_temp(0);
        // Retract to the standard pre-park distance so the nozzle does not ooze while parked, then
        // park clear of the cleaner. retract_to() only moves the delta to the target, so it won't
        // over-retract (pull the filament out of the gears) if the print already had it retracted.
        // We block the gcode stream here (= effective pause); print_pause() + wait would deadlock
        // this gcode processor (BFW-8821).
        mapi::retract_to(STANDARD_RETRACT_LENGTH, buddy::standard_feedrates::extruder(buddy::standard_feedrates::Extruder::retract, filament));
    }
    mapi::home_if_needed_and_park(mapi::get_parking_position(mapi::ParkPosition::empty_wastebin));

    // full=true: the bin hit capacity, so Ignore is offered to stop checking it for this print.
    const auto prompt = full ? PhaseWastebinEmptying::prompt_full : PhaseWastebinEmptying::prompt_empty;
    fsm.change(prompt);

    switch (marlin_server::wait_for_response(prompt)) {
    case Response::Done:
        mark_emptied(); // bin emptied -> reset the counter
        break;
    case Response::Ignore:
        set_ignored_for_print(true); // stop checking the bin for the rest of this print
        break;
    default:
        break;
    }

    if (!printing) {
        return; // stay parked
    }

    fsm.change(PhaseWastebinEmptying::raising_bed);
    // Park over in the nozzle cleaner so that reheating blob lands in the wastebin
    mapi::park(mapi::get_parking_position(mapi::ParkPosition::purge));
    // Move the most of the Z travel over the wastebin
    constexpr float return_clearance = 5;
    const MachinePosXYZE over_bin = current_machine_position().with_z(std::max(resume_machine_z, planner.max_printed_z + return_clearance));
    line_to_machine_pos(over_bin, NOZZLE_PARK_Z_FEEDRATE, { .ignore_e_factor = false });
    // Let the bed finish rising before announcing the heat-up, so the screen matches what moves.
    planner.synchronize();

    if (tool.has_value()) {
        fsm.change(PhaseWastebinEmptying::heating);
        // Reheat over the cleaner so heat-up ooze drips into the bin, not onto the print.
        Hotend::for_tool(*tool).set_nozzle_target_temp(resume_temp);
        thermalManager.wait_for_hotend(*tool, { .no_wait_for_cooling = false });

        fsm.change(PhaseWastebinEmptying::purging);
        // The nozzle stays picked and residual heating is oozing the filament, the nozzle needs to be primed to return to printing
        // It ends autoretracted, so on success declare E restored and let the deretract below no-op
        // On failure E is untouched and the deretract restores the pre-park retract as before
        if (!thermalManager.tooColdToExtrude(*tool)
            && nozzle_cleaner::load_and_execute(nozzle_cleaner::Sequence::purge_clean)) {
            sync_e_position_to(resume_e);
        }
    }

    fsm.change(PhaseWastebinEmptying::returning);
    // Traverse XY back (park routes around the cleaner) at that clearance height so we never drag
    // over the print, then drop to the saved machine Z and restore E.
    mapi::park(mapi::ParkingPosition { .x = resume_pos.x, .y = resume_pos.y });
    line_to_machine_pos(current_machine_position().with_z(resume_machine_z), NOZZLE_PARK_Z_FEEDRATE, { .ignore_e_factor = false });
    planner.synchronize();
    mapi::extruder_move(resume_e - current_position.e, buddy::standard_feedrates::extruder(buddy::standard_feedrates::Extruder::deretract, filament));
}

bool WastebinWatcher::print_will_overfill() const {
    if (is_full()) {
        return true;
    }
    const std::optional<float> projected = projected_print_fill();
    return projected.has_value() && fill_level() + *projected > static_cast<float>(capacity());
}

std::optional<float> WastebinWatcher::projected_print_fill() const {
    const GCodeInfo &gcode = GCodeInfo::getInstance();
    const auto total = gcode.get_total_toolchanges();
    if (!total.has_value()) {
        return std::nullopt;
    }

    // The gcode does not say how the tool changes split between the tools, assume evenly
    std::array<float, EXTRUDERS> used_nozzle_diameters_mm;
    size_t used_count = 0;
    for (const GCodeInfo::ExtruderInfo &extruder : gcode.get_per_extruder_info()) {
        if (extruder.used()) {
            used_nozzle_diameters_mm[used_count++] = extruder.nozzle_diameter.value_or(NAN);
        }
    }
    return static_cast<float>(*total) * wastebin_volumes::mean_blob_relative_volume({ used_nozzle_diameters_mm.data(), used_count });
}

void WastebinWatcher::reset_print_progress() {
    // The bin being full before the print is the job of the pre-print check
    full_handled_ = is_full();
    toolchanges_this_print_ = 0;
}

void WastebinWatcher::set_ignored_for_print(bool ignored) {
    ignored_for_print_ = ignored;
}

void WastebinWatcher::mark_emptied() {
    Odometer_s::instance().reset_wastebin_droppings();
}

uint32_t WastebinWatcher::capacity() const {
    return config_store().nozzle_cleaner_extended_capacity.get()
        ? NOZZLE_CLEANER_WASTEBIN_CAPACITY_EXTENDED
        : NOZZLE_CLEANER_WASTEBIN_CAPACITY_BASIC;
}

float WastebinWatcher::fill_level() const {
    return Odometer_s::instance().get_wastebin_droppings();
}

bool WastebinWatcher::is_full() const {
    return fill_level() >= static_cast<float>(capacity());
}

uint32_t WastebinWatcher::fill_percent() const {
    return static_cast<uint32_t>(std::max(fill_level(), 0.f) * 100.f / static_cast<float>(capacity()));
}

uint32_t WastebinWatcher::projected_print_fill_percent() const {
    return static_cast<uint32_t>(std::ceil(projected_print_fill().value_or(0.f) * 100.f / static_cast<float>(capacity())));
}

std::optional<uint32_t> WastebinWatcher::expected_remaining_toolchanges() const {
    const auto total = GCodeInfo::getInstance().get_total_toolchanges();
    if (!total.has_value()) {
        return std::nullopt;
    }
    const uint32_t done = toolchanges_this_print_;
    return *total > done ? *total - done : 0;
}

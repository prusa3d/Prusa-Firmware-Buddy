#include "cold_start.hpp"
#include "cold_start_logic.hpp"

#include <algorithm>
#include <atomic>
#include <memory>

#include <feature/chamber/chamber.hpp>
#include <feature/print_status_message/print_status_message_mgr.hpp>
#include <module/temperature.h>
#include <timing.h>
#include <tool/hotend/hotend.hpp>

#include <option/has_indx.h>
#if HAS_INDX()
    #include <puppies/INDX.hpp>
#endif

#include <option/has_ac_controller.h>
#if HAS_AC_CONTROLLER()
    #include <puppies/ac_controller.hpp>
#endif

namespace buddy::cold_start {

namespace {
    Logic logic;
    std::atomic<bool> chamber_fault_ = false;
    std::atomic<bool> mintemp_relaxed_ = false;
    std::atomic<bool> nozzle_locked_ = false;
} // namespace

void step() {
    Inputs in;
    in.now_s = ticks_s();
    in.chamber = chamber().thermistor_temperature();
#if HAS_AC_CONTROLLER()
    // Taken from the controller in one read: degBed() is 0 °C while it has no data,
    // and that must not pass for a cold bed
    const auto bed_temp = puppies::ac_controller.get_bed_temp();
    in.bed_valid = bed_temp.has_value();
    in.bed = bed_temp.value_or(0);
#else
    in.bed = thermalManager.degBed();
#endif
    in.bed_heating = thermalManager.degTargetBed() > 0 || thermalManager.temp_bed.soft_pwm_amount > 0;

    for (const auto tool : PhysicalToolIndex::all()) {
        const Hotend &hotend = Hotend::for_tool(tool);

        // INDX: tools parked in the dock have no reading and are not heated, whatever their target says
        if (!hotend.is_thermally_managed()) {
            continue;
        }

        const auto nozzle_temp = hotend.nozzle_temp();
        if (nozzle_temp.has_value()) {
            in.nozzle = std::min(in.nozzle.value_or(nozzle_temp.value()), nozzle_temp.value());
        }

        if (hotend.is_cold_held()) {
            in.nozzle_requested = true;
        } else {
            in.nozzle_heating |= hotend.nozzle_target_temp() > 0 || hotend.nozzle_heater_pwm() > PWM255(0);
        }

#if HAS_TEMP_HEATBREAK
        in.heatbreak = hotend.heatbreak_temp();
#endif
    }

#if HAS_INDX()
    // The head electronics have their own limits, checked by the head itself once it is told to heat
    in.head_expected = true;
    if (puppies::indx.get_temps_valid()) {
        in.head = std::min<float>(puppies::indx.get_board_temperature(), puppies::indx.get_tpis_ambient_temperature());
    }
#endif

    const Outputs out = logic.step(in);
    chamber_fault_ = out.chamber_fault;
    mintemp_relaxed_ = out.mintemp_relaxed;
    nozzle_locked_ = out.nozzle_locked;

    // Tell the user why the nozzle does not heat. Plain status line; a proper dialog needs an error code.
    static bool hold_announced = false;
    if (in.nozzle_requested && out.nozzle_locked && !hold_announced) {
        static constexpr const char message[] = "Too cold: nozzle heats after warm-up";
        print_status_message().show_temporary<PrintStatusMessage::custom>({ std::shared_ptr<const char[]>(message, [](const char *) {}) }, 60 * 1000);
    }
    hold_announced = in.nozzle_requested && out.nozzle_locked;

    if (!out.nozzle_locked) {
        for (const auto tool : PhysicalToolIndex::all()) {
            Hotend &hotend = Hotend::for_tool(tool);

            // A tool that was just picked is released only after its reading went through the logic above
            if (hotend.is_cold_held() && (!hotend.is_thermally_managed() || hotend.nozzle_temp().has_value())) {
                hotend.release_cold_hold();
            }
        }
    }
}

bool chamber_fault() {
    return chamber_fault_;
}

bool mintemp_relaxed() {
    return mintemp_relaxed_;
}

bool nozzle_locked() {
    return nozzle_locked_;
}

} // namespace buddy::cold_start

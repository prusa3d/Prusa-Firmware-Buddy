#include <option/has_wastebin_counter.h>
#include <option/has_wastebin_fill_tracking.h>
#include <marlin_stubs/PrusaGcodeSuite.hpp>
#include <gcode/gcode_parser.hpp>
#include <odometer.hpp>
#if HAS_WASTEBIN_FILL_TRACKING()
    #include <feature/wastebin_watcher/wastebin_watcher.hpp>
#endif

static_assert(HAS_WASTEBIN_COUNTER());

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M1986: Empty the wastebin
 *
 * Without parameters, on INDX: parks the head clear of the cleaner, prompts the user to empty the
 * bin and resets the counter on confirm (behind the "Empty Nozzle Cleaner" menu action, lives in
 * WastebinWatcher).
 *
 * The `R` argument can be used on other printers with wastebin counter to reset it.
 *
 *#### Usage
 *
 *    M1986 [ R ]
 *
 *#### Parameters
 *
 * - `R` - Only reset the wastebin counter, without parking or prompting (the bin was emptied already)
 */
void PrusaGcodeSuite::M1986() {
    GCodeParser2 parser;
    if (!parser.parse_marlin_command()) {
        return;
    }

    if (parser.option<bool>('R').value_or(false)) {
        Odometer_s::instance().reset_wastebin_droppings();
        return;
    }

#if HAS_WASTEBIN_FILL_TRACKING()
    WastebinWatcher::instance().pause_to_empty(/*full=*/false);
#endif
}

/** @}*/

#include <puppies/puppy_task.hpp>

#include "Marlin/src/module/prusa/toolchanger.h"
#include "Marlin/src/module/stepper.h"
#include <utils/algorithm_extensions.hpp>
#include <buddy/bootstrap_state.hpp>
#include <cmsis_os.h>
#include <common/bsod.h>
#include <common/timing.h>
#include <freertos/timing.hpp>
#include <logging/log.hpp>
#include <optional>
#include <option/has_toolchanger.h>
#include <tasks.hpp>
#include <option/has_indx.h>

#include <option/has_dwarf.h>
#if HAS_DWARF()
    #include <puppies/Dwarf.hpp>
#endif

#include <option/has_indx_head.h>
#if HAS_INDX_HEAD()
    #include <puppies/INDX.hpp>
#endif

#include <option/has_ac_controller.h>
#if HAS_AC_CONTROLLER()
    #include <puppies/ac_controller.hpp>
#endif

#include <option/has_tool_offset_sensor.h>
#if HAS_TOOL_OFFSET_SENSOR()
    #include <puppies/tool_offset_sensor.hpp>
#endif

#include <option/has_anfc.h>
#if HAS_ANFC()
    #include <anfc/modbus.hpp>
    #include <feature/openprinttag/request_manager.hpp>
#endif

#include <option/has_puppy_modularbed.h>
#if HAS_PUPPY_MODULARBED()
    #include <puppies/modular_bed.hpp>
#endif

#include <option/has_xbuddy_extension.h>
#if HAS_XBUDDY_EXTENSION()
    #include <puppies/xbuddy_extension_bootstrap.hpp>
    #include <puppies/xbuddy_extension.hpp>
#endif

#include <option/has_xl_can.h>
#if HAS_XL_CAN()
    #include <puppies/xl_can.hpp>
    #include <puppies/xl_can_bootstrap.hpp>
    #include <common/extended_printer_type.hpp>
    #include <config_store/store_instance.hpp>
#endif

#include <option/has_cyphal.h>
#if HAS_CYPHAL()
    #include <puppies/cyphal_node_table_host.hpp>
#endif

#include <option/has_htcontroller.h>
#if HAS_HTCONTROLLER()
    #include <puppies/htcontroller.hpp>
#endif

#if HAS_AC_CONTROLLER() || HAS_TOOL_OFFSET_SENSOR()
    #include <puppies/cyphal_bridge_host.hpp>
#endif

#include <option/has_mmu2.h>
#if HAS_MMU2()
    #include <puppies/mmu.hpp>
#endif

#include <option/has_puppy_bootstrap.h>
#if HAS_PUPPY_BOOTSTRAP()
    #include <puppies/PuppyBootstrap.hpp>
#endif

/// Set this to true when debugging puppy task issues.
///
/// This is useful especially for debugging XBE crashes, without this the puppy
/// task would reset running puppy and retry the bootstrap procedure, making
/// the debugging session impossible.
///
/// MAKE SURE TO ALWAYS REVERT THIS TO FALSE BEFORE MERGING!
#define PUPPY_TASK_DEBUG() false

LOG_COMPONENT_DEF(Puppies, logging::Severity::debug);

namespace buddy::puppies {

#if HAS_ANFC()
namespace {
    class AnfcModbusClient final : public anfc::modbus::Client {
    private:
        PuppyModbus &bus;

    public:
        explicit AnfcModbusClient(PuppyModbus &bus)
            : bus { bus } {}

        bool read(anfc::Device device, anfc::modbus::Event &event) final {
            return bus.read_input_registers(anfc::modbus::server_address(device), event);
        }

        bool write(anfc::Device device, const anfc::modbus::Request &request) final {
            return bus.write_holding_registers(anfc::modbus::server_address(device), request);
        }

        bool write(anfc::Device device, const anfc::modbus::AcceptEvent &accept_event) final {
            return bus.write_holding_registers(anfc::modbus::server_address(device), accept_event);
        }
    };
} // namespace
#endif

#if HAS_HTCONTROLLER()
static_assert(HAS_PUPPY_BOOTSTRAP(), "A lost HT controller is restarted through its bootloader");

namespace {
    /// Keeps the optional HT controller alive from the loop. Refreshes it while it answers, and brings a lost one
    /// back every few seconds, first through its application, then through its bootloader. It never leaves the loop
    /// and never resets anything. The printer's own recovery (loop exit, full bootstrap) handles the required puppies
    /// and bootstraps the controller with them.
    class HtControllerKeeper final {
    public:
        explicit HtControllerKeeper(PuppyBootstrap &bootstrap)
            : bootstrap(bootstrap) {}

        /// One loop cycle. True when the refresh of a running controller succeeded.
        [[nodiscard]] bool step(PuppyModbus &bus, uint32_t now_ms) {
            if (htcontroller.is_enabled()) {
                const CommunicationStatus status = htcontroller.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    // Optional puppy: the printer keeps running without it
                    log_error(Puppies, "htcontroller.refresh() ERROR, continuing without it");
                    htcontroller.mark_lost();
                    last_retry_ms = now_ms;
                    stage = Stage::application;
                }
                return status == CommunicationStatus::OK;
            }
            if (htcontroller.get_presence() != HtController::Presence::lost || ticks_diff(now_ms, last_retry_ms) < retry_period_ms) {
                return false;
            }
            // A request to a silent puppy holds the bus for a timeout: one stage per retry, and the retries sparse
            last_retry_ms = now_ms;
            retry(bus);
            return false;
        }

    private:
        static constexpr int32_t retry_period_ms = 3000;

        enum class Stage : uint8_t {
            application, ///< the application may still run: scan it at its Modbus address
            bootloader_probe, ///< silent application: look for the bootloader at the boot address
            bootloader_fingerprint, ///< the bootloader is computing the fingerprint. Read it and start the application.
        };

        void retry(PuppyModbus &bus) {
            switch (stage) {

            case Stage::application: {
                auto err_supressor = PuppyModbus::ErrorLogSupressor();
                if (htcontroller.retry_scan(bus) == CommunicationStatus::OK) {
                    log_info(Puppies, "htcontroller answering again");
                    htcontroller.mark_running();
                    return;
                }
                log_debug(Puppies, "htcontroller application silent%s", bootloader_probing ? ", probing its bootloader next" : "");
                stage = bootloader_probing ? Stage::bootloader_probe : Stage::application;
                return;
            }

            case Stage::bootloader_probe:
                switch (bootstrap.probe_bootloader(Dock::HTCONTROLLER)) {
                case PuppyBootstrap::DiscoverResult::found:
                    if (const auto salt = bootstrap.start_fingerprint(Dock::HTCONTROLLER)) {
                        fingerprint_salt = *salt;
                        log_info(Puppies, "htcontroller sits in its bootloader, checking its firmware");
                        stage = Stage::bootloader_fingerprint;
                        return;
                    }
                    log_warning(Puppies, "htcontroller bootloader found, fingerprint request not sent");
                    break;
                case PuppyBootstrap::DiscoverResult::silent:
                    log_debug(Puppies, "htcontroller bootloader silent too");
                    break;
                case PuppyBootstrap::DiscoverResult::contested:
                    log_warning(Puppies, "htcontroller boot address answered, but not by its bootloader");
                    break;
                }
                stage = Stage::application;
                return;

            case Stage::bootloader_fingerprint:
                switch (bootstrap.start_app_if_intact(Dock::HTCONTROLLER, fingerprint_salt)) {
                case PuppyBootstrap::AppStart::started:
                    log_info(Puppies, "htcontroller restarted from its bootloader");
                    break;
                case PuppyBootstrap::AppStart::fingerprint_mismatch:
                    log_error(Puppies, "htcontroller firmware differs from the stored one, left for the next bootstrap");
                    bootloader_probing = false;
                    break;
                case PuppyBootstrap::AppStart::no_firmware_file:
                    log_error(Puppies, "htcontroller firmware file missing, left for the next bootstrap");
                    bootloader_probing = false;
                    break;
                case PuppyBootstrap::AppStart::no_fingerprint:
                    log_warning(Puppies, "htcontroller bootloader reset again, no fingerprint to check");
                    break;
                case PuppyBootstrap::AppStart::no_answer:
                    log_warning(Puppies, "htcontroller bootloader stopped answering");
                    break;
                case PuppyBootstrap::AppStart::refused:
                    log_warning(Puppies, "htcontroller bootloader refused the fingerprint, starts the application only if intact");
                    break;
                }
                stage = Stage::application;
                return;
            }
        }

        PuppyBootstrap &bootstrap;
        Stage stage = Stage::application;
        uint32_t fingerprint_salt = 0; ///< from the request that entered Stage::bootloader_fingerprint
        uint32_t last_retry_ms = ticks_ms();
        bool bootloader_probing = true; ///< off after a fingerprint mismatch or a missing file, until the next full bootstrap
    };
} // namespace
#endif

static std::atomic<bool> stop_request = false; // when this is set to true, puppy task will gracefully stop its execution

static void puppy_run_timeout() {
#if PUPPY_TASK_DEBUG()
    // #error dead code found by automatic analyses (see BFW-5461)
    log_error(Puppies, "ErrCode::ERR_SYSTEM_PUPPY_RUN_TIMEOUT");
    osDelay(1000);
#else
    fatal_error(ErrCode::ERR_SYSTEM_PUPPY_RUN_TIMEOUT);
#endif
}

#if HAS_XBUDDY_EXTENSION()
static bool xbe_requires_reset = false;
static void xbuddy_extension_verify_running(PuppyModbus &bus) {
    // usually takes 50ms but let's be generous
    constexpr auto timeout_ms = 200;

    const auto start_ms = ticks_ms();
    for (;;) {
        if (xbuddy_extension.ping(bus) != CommunicationStatus::ERROR) {
            return;
        }
        if (ticks_diff(ticks_ms(), start_ms) > timeout_ms) {
            puppy_run_timeout();
        }
    }
}
#endif

#if HAS_TOOL_OFFSET_SENSOR()
[[nodiscard]] bool is_tool_offset_sensor_required() {
    #if PRINTER_IS_PRUSA_XL()
    return xl_can.is_enabled() && prusa_toolchanger.get_num_enabled_tools() > 1;
    #elif HAS_INDX()
    return true;
    #else
        #error
    #endif
}
#endif

#if HAS_XL_CAN()
static bool xl_can_requires_reset = false;
static void xl_can_verify_running(PuppyModbus &bus) {
    constexpr auto timeout_ms = 200;
    const auto start_ms = ticks_ms();
    for (;;) {
        if (xl_can.ping(bus) != CommunicationStatus::ERROR) {
            return;
        }
        if (ticks_diff(ticks_ms(), start_ms) > timeout_ms) {
            puppy_run_timeout();
        }
    }
}
#endif

#if HAS_PUPPY_BOOTSTRAP()
static void verify_puppies_running(PuppyModbus &bus) {
    // wait for all the puppies to be reacheable
    log_info(Puppies, "Waiting for puppies to boot");

    auto err_supressor = PuppyModbus::ErrorLogSupressor();

    constexpr uint32_t WAIT_TIME = 5000;
    auto reacheability_wait_start = ticks_ms();
    do {
        bool modular_bed_ok = true;
    #if HAS_PUPPY_MODULARBED()
        modular_bed_ok = modular_bed.ping(bus) != CommunicationStatus::ERROR;
    #endif

        uint8_t num_dwarfs_ok = 0, num_dwarfs_dead = 0;
    #if HAS_DWARF()
        for (Dwarf &dwarf : dwarfs) {
            if (dwarf.is_enabled()) {
                if (dwarf.ping(bus) != CommunicationStatus::ERROR) {
                    ++num_dwarfs_ok;
                } else {
                    ++num_dwarfs_dead;
                }
            }
        }
    #endif
        bool indx_head_ok = true;
    #if HAS_INDX_HEAD()
        indx_head_ok = buddy::puppies::indx.ping(bus) != CommunicationStatus::ERROR;
    #endif

        bool xl_can_ok = true;
    #if HAS_XL_CAN()
        xl_can_ok = !buddy::puppies::xl_can.is_enabled() || (buddy::puppies::xl_can.ping(bus) != CommunicationStatus::ERROR);
    #endif

        bool htcontroller_ok = true;
    #if HAS_HTCONTROLLER()
        htcontroller_ok = !htcontroller.is_enabled() || (htcontroller.ping(bus) != CommunicationStatus::ERROR);
    #endif

        if (num_dwarfs_dead == 0 && modular_bed_ok && indx_head_ok && xl_can_ok && htcontroller_ok) {
            log_info(Puppies, "All puppies are reacheable. Continuing");
            return;
        } else if (ticks_diff(reacheability_wait_start + WAIT_TIME, ticks_ms()) > 0) {
            log_info(Puppies, "Puppies not ready (dwarfs_num: %d/%d, bed: %i, indx: %i, xl_can: %i, htcontroller: %i), waiting another 200 ms",
                num_dwarfs_ok, num_dwarfs_ok + num_dwarfs_dead, static_cast<int>(modular_bed_ok), static_cast<int>(indx_head_ok), static_cast<int>(xl_can_ok), static_cast<int>(htcontroller_ok));
            osDelay(200);
            continue;
        } else {
    #if HAS_HTCONTROLLER()
            if (num_dwarfs_dead == 0 && modular_bed_ok && indx_head_ok && xl_can_ok) {
                // Only the optional htcontroller is silent: the printer runs without it, the puppy task keeps retrying it
                log_error(Puppies, "htcontroller not responding, continuing without it");
                htcontroller.mark_lost();
                return;
            }
    #endif
            puppy_run_timeout();
        }
    } while (true);
}
#endif

static void puppy_task_loop(PuppyModbus &bus
#if HAS_HTCONTROLLER()
    ,
    PuppyBootstrap &bootstrap
#endif
) {
#if HAS_TOOLCHANGER() && HAS_DWARF()
    size_t slow_stage = 0; ///< Switch slow action
#endif
#if HAS_HTCONTROLLER()
    HtControllerKeeper htcontroller_keeper(bootstrap); // fresh after every bootstrap
#endif

    // periodically update puppies until there is a failure
    while (true) {
        if (stop_request) {
            return;
        }

        [[maybe_unused]] uint32_t cycle_ticks = ticks_ms(); ///< Only one tick read per cycle, value will be reused by last_ticks_ms()
        // One slow action
        bool worked = false;

#if HAS_TOOLCHANGER() && HAS_DWARF()
        if (!prusa_toolchanger.update(bus)) {
            return;
        }
        // Get dwarf that is selected
        // The source variable is set in this thread in prusa_toolchanger.update() called above, so no race
        auto &active = prusa_toolchanger.getActiveToolOrFirst(); ///< Currently selected dwarf

        // Fast fifo pull from selected dwarf
        if (active.is_selected()) {
            bool more = true; ///< Pull while there is something in fifo
            // Pull fifo only this many times
            for (int active_fifo_attempts = 5; more && active_fifo_attempts > 0; active_fifo_attempts--) {
                if (active.pull_fifo(bus, more) == CommunicationStatus::ERROR) {
                    return;
                }
            }
        } else {
            osDelay(1); // No dwarf is selected, wait a bit
        }

        size_t orig_stage = slow_stage;
        do {
            // Increment stage, there are 2 actions per dwarf and one modular bed
            if (++slow_stage >= (2 * std::size(dwarfs) + 1)) {
                slow_stage = 0;
            }

            if (slow_stage / 2 < std::size(dwarfs)) { // Two actions per dwarf
                auto &dwarf = dwarfs[PhysicalToolIndex::from_raw(slow_stage / 2)];
                if (!dwarf.is_enabled()) {
                    continue; // skip if this dwarf is not enabled
                }

                if (slow_stage % 2) {
                    if (&active == &dwarf) {
                        continue; // Skip selected dwarf
                    }

                    // Fast refresh of non-selected dwarf
                    CommunicationStatus status = dwarf.fifo_refresh(bus, cycle_ticks);
                    if (status == CommunicationStatus::ERROR) {
                        return;
                    }
                    worked |= status == CommunicationStatus::OK;
                } else {
                    // Slow refresh of non-selected dwarf
                    CommunicationStatus status = dwarf.refresh(bus);
                    if (status == CommunicationStatus::ERROR) {
                        return;
                    }
                    worked |= status == CommunicationStatus::OK;
                }
            } else
#endif

#if HAS_PUPPY_MODULARBED()
            {
                // Try slow refresh of modular bed
                if (modular_bed.refresh(bus) == CommunicationStatus::ERROR) {
                    return;
                }
            }
#endif
#if HAS_INDX_HEAD()
            {
                bool more = true; ///< Pull while there is something in fifo
                // Pull fifo only this many times
                for (int active_fifo_attempts = 5; more && active_fifo_attempts > 0; active_fifo_attempts--) {
                    if (buddy::puppies::indx.pull_fifo(bus, more) == CommunicationStatus::ERROR) {
                        log_error(Puppies, "Loop exit: indx.pull_fifo() ERROR");
    #if !PUPPY_TASK_DEBUG()
                        return;
    #endif
                    }
                }

                // Try slow refresh of INDX
                CommunicationStatus status = indx.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    log_error(Puppies, "Loop exit: indx.refresh() ERROR");
    #if !PUPPY_TASK_DEBUG()
                    return;
    #endif
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif
#if HAS_HTCONTROLLER()
            worked |= htcontroller_keeper.step(bus, cycle_ticks);
#endif
#if HAS_XBUDDY_EXTENSION()
            {
                // TODO: Deal with possibility of extension being optional
                CommunicationStatus status = xbuddy_extension.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    log_error(Puppies, "Loop exit: xbuddy_extension.refresh() ERROR");
    #if !PUPPY_TASK_DEBUG()
                    xbe_requires_reset = true;
                    return;
    #endif
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif
#if HAS_XL_CAN()
            if (xl_can.is_enabled()) {
                CommunicationStatus status = xl_can.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    log_error(Puppies, "Loop exit: xl_can.refresh() ERROR");
    #if !PUPPY_TASK_DEBUG()
                    // Force re-bootstrap of the bridge on recovery; otherwise MB
                    // stays held in reset (PC13) and never re-enumerates. Mirrors
                    // xbe_requires_reset above.
                    xl_can_requires_reset = true;
                    return;
    #endif
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif
#if HAS_AC_CONTROLLER()
            {
                CommunicationStatus status = ac_controller.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    return;
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif
#if HAS_TOOL_OFFSET_SENSOR()
            if (tool_offset_sensor.is_enabled()) {
                CommunicationStatus status = tool_offset_sensor.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    return;
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif
#if HAS_MMU2()
            {
                CommunicationStatus status = mmu.refresh(bus);
                if (status == CommunicationStatus::ERROR) {
                    // Actually, failed MMU communication is not an issue on this level.
                    // Timeout and retries are being handled on the protocol_logic level
                    // while MODBUS purely serves as a pass-through transport media
                    // -> no need to panic when MMU doesn't communicate now
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif
#if HAS_ANFC()
            {
                AnfcModbusClient client { bus };
                const CommunicationStatus status = buddy::openprinttag::manager().step(client);
                if (status == CommunicationStatus::ERROR) {
                    // ANFC communication failure is not an issue on this level
                    // Retries are handled inside the manager
                }

                worked |= status == CommunicationStatus::OK;
            }
#endif

#if HAS_TOOLCHANGER() && HAS_DWARF()
        } while (!worked && slow_stage != orig_stage); // End if we did some work or if no stage has anything to do
#endif
        if (worked) {
            freertos::yield();
        } else {
            freertos::delay(1);
        }
    }
}

static bool puppy_initial_scan(PuppyModbus &bus) {
    // init each puppy
#if HAS_XBUDDY_EXTENSION()
    // TODO: Eventually, there'll be printers that have the extension as
    // optional at runtime - we'll have to deal with that somehow.
    if (xbuddy_extension.initial_scan(bus) == CommunicationStatus::ERROR) {
        xbe_requires_reset = true;
        return false;
    }
#endif

#if HAS_DWARF()
    for (Dwarf &dwarf : dwarfs) {
        if (dwarf.is_enabled()) {
            if (dwarf.initial_scan(bus) == CommunicationStatus::ERROR) {
                return false;
            }
        }
    }
#endif

#if HAS_INDX_HEAD()
    if (indx.initial_scan(bus) == CommunicationStatus::ERROR) {
        return false;
    }

#endif

#if HAS_HTCONTROLLER()
    if (htcontroller.is_enabled() && htcontroller.initial_scan(bus) == CommunicationStatus::ERROR) {
        // Optional puppy: the printer runs without it, the puppy task keeps retrying it
        log_error(Puppies, "htcontroller.initial_scan() ERROR, continuing without it");
        htcontroller.mark_lost();
    }
#endif

#if HAS_XL_CAN()
    if (xl_can.is_enabled() && xl_can.initial_scan(bus) == CommunicationStatus::ERROR) {
        xl_can_requires_reset = true;
        return false;
    }
#endif

#if HAS_PUPPY_MODULARBED()
    if (modular_bed.initial_scan(bus) == CommunicationStatus::ERROR) {
        return false;
    }
#endif

    return true;
}

/// The Modbus puppies reset themselves after 30 s without a request addressed to them.
/// Every wait before the main loop calls this, because nothing else talks to them meanwhile.
/// It sends one ping to each puppy per second.
[[maybe_unused]] static void keep_modbus_puppies_alive([[maybe_unused]] PuppyModbus &bus, uint32_t &last_ms) {
    constexpr int32_t keep_alive_period_ms = 1000;
    const uint32_t now = ticks_ms();
    if (ticks_diff(now, last_ms) < keep_alive_period_ms) {
        return;
    }
    last_ms = now;
    // A puppy that does not answer is the main loop's to handle; the wait must not stop for it.
    // No retries: the next ping comes in a second, and a retry only holds the wait up.
    [[maybe_unused]] constexpr size_t retries = 0;
#if HAS_DWARF()
    for (Dwarf &dwarf : dwarfs) {
        if (dwarf.is_enabled() && dwarf.ping(bus, retries) == CommunicationStatus::ERROR) {
            log_warning(Puppies, "Dwarf keep-alive ping failed");
        }
    }
#endif
#if HAS_PUPPY_MODULARBED()
    if (modular_bed.ping(bus, retries) == CommunicationStatus::ERROR) {
        log_warning(Puppies, "Modular bed keep-alive ping failed");
    }
#endif
#if HAS_HTCONTROLLER()
    if (htcontroller.is_enabled() && htcontroller.ping(bus, retries) == CommunicationStatus::ERROR) {
        log_warning(Puppies, "HT controller keep-alive ping failed");
    }
#endif
}

#if HAS_AC_CONTROLLER() || HAS_TOOL_OFFSET_SENSOR()
namespace {
    struct CyphalNodeWait {
        xbuddy_extension::NodeName node_name;
        /// Shown on the error screen when the node is missing
        const char *display_name;
        BootstrapStage unknown_stage;
        BootstrapStage verify_stage;
        BootstrapStage flash_stage;
        BootstrapStage ready_stage;
        /// How long the node may stay unknown. Without a value the wait has no limit.
        std::optional<int32_t> absent_timeout_ms;
    };
} // namespace

/// Waits until a node behind the Cyphal bridge is verified, flashed if needed, and ready.
/// A node that stays unknown longer than its limit ends in a fatal error naming it.
/// @return false on a communication error with the bridge host
[[nodiscard]] static bool wait_for_cyphal_node(PuppyModbus &bus, const CyphalNodeWait &wait) {
    const CyphalNodeTableHost &node_table = cyphal_node_table();
    auto &bridge_host = cyphal_bridge_host();
    uint32_t last_seen_ms = ticks_ms();
    uint32_t last_keep_alive_ms = ticks_ms();

    for (;;) {
        // The main loop is not running yet, so the bridge host is refreshed here. Without it
        // the bridge cannot verify or flash the node, and its heartbeat stops being healthy,
        // which puts the node into its safe state. As often as possible: the bridge waits
        // for every firmware chunk.
        if (bridge_host.refresh(bus) == CommunicationStatus::ERROR) {
            return false;
        }
        keep_modbus_puppies_alive(bus, last_keep_alive_ms);

        using xbuddy_extension::NodeState;
        switch (node_table.get_node_state(wait.node_name)) {
        case NodeState::unknown:
            if (wait.absent_timeout_ms && ticks_diff(ticks_ms(), last_seen_ms) > *wait.absent_timeout_ms) {
                fatal_error(ErrCode::ERR_SYSTEM_PUPPY_NOT_RESPONDING, wait.display_name);
            }
            bootstrap_state_set(0, wait.unknown_stage);
            break;
        case NodeState::verify:
            last_seen_ms = ticks_ms();
            bootstrap_state_set(0, wait.verify_stage);
            break;
        case NodeState::flash: {
            last_seen_ms = ticks_ms();
            // The bridge flashes one node at a time, so the progress may belong to another node
            const bool is_flashing_this_node = bridge_host.get_flash_file_id() == xbuddy_extension::firmware_file_id(wait.node_name);
            bootstrap_state_set(is_flashing_this_node ? bridge_host.get_flash_progress_percent() : 0, wait.flash_stage);
            break;
        }
        case NodeState::ready:
            bootstrap_state_set(0, wait.ready_stage);
            return true;
        }
    }
}
#endif

#if HAS_AC_CONTROLLER()
constexpr CyphalNodeWait ac_controller_wait {
    .node_name = xbuddy_extension::NodeName::cz_prusa3d_honeybee_ac_controller,
    .display_name = "AC_CONTROLLER",
    .unknown_stage = BootstrapStage::ac_controller_unknown,
    .verify_stage = BootstrapStage::ac_controller_verify,
    .flash_stage = BootstrapStage::ac_controller_flash,
    .ready_stage = BootstrapStage::ac_controller_ready,
    .absent_timeout_ms = std::nullopt,
};
#endif

#if HAS_TOOL_OFFSET_SENSOR()
constexpr CyphalNodeWait tool_offset_sensor_wait {
    .node_name = xbuddy_extension::NodeName::cz_prusa3d_honeybee_tool_offset_sensor,
    .display_name = "TOOL_OFFSET_SENSOR",
    .unknown_stage = BootstrapStage::tool_offset_sensor_unknown,
    .verify_stage = BootstrapStage::tool_offset_sensor_verify,
    .flash_stage = BootstrapStage::tool_offset_sensor_flash,
    .ready_stage = BootstrapStage::tool_offset_sensor_ready,
    .absent_timeout_ms = 10'000,
};
#endif

#if HAS_INDX_HEAD()
[[nodiscard]] static bool indx_head_power_on(PuppyModbus &bus) {
    // This function only works for these printers.
    static_assert(PRINTER_IS_PRUSA_COREONE() || PRINTER_IS_PRUSA_COREONEL());

    // INDX head is vital part of the printer, there is no upper limit
    // on how long we are willing to wait for power-up.
    for (;;) {
        switch (xbuddy_extension.set_mmu_power(bus, true)) {
        case CommunicationStatus::OK:
            return true;
        case CommunicationStatus::ERROR:
            return false;
        case CommunicationStatus::SKIPPED:
            continue;
        }
    }
}
#endif

void run() {
    TaskDeps::wait(TaskDeps::Tasks::puppy_task_start);

    PuppyModbus &bus = buddy::puppies::puppyModbus;
    [[maybe_unused]] bool first_run = true;

#if HAS_PUPPY_BOOTSTRAP()
    // by default, we want one modular bed and one dwarf
    PuppyBootstrap::BootstrapResult minimal_puppy_config = PuppyBootstrap::MINIMAL_PUPPY_CONFIG;
    PuppyBootstrap puppy_bootstrap { PuppyModbus::share_buffer() };
#endif

    do {
#if HAS_XBUDDY_EXTENSION()
        if (first_run || xbe_requires_reset) {
            {
                BootloaderProtocol bootloader_protocol { PuppyModbus::share_buffer().data() };
                xbuddy_extension_bootstrap(bootloader_protocol);
            }
            xbuddy_extension_verify_running(bus);
        }
#endif

#if HAS_INDX_HEAD()
        if (first_run || xbe_requires_reset) {
            if (!indx_head_power_on(bus)) {
                break; // go to puppy recovery
            }
        }
#endif

#if HAS_XBUDDY_EXTENSION()
        xbe_requires_reset = false;
#endif

#if HAS_XL_CAN()
        constexpr auto xls_index = stdext::index_of(extended_printer_type_model, PrinterModel::xls);
        constexpr auto xl_index = stdext::index_of(extended_printer_type_model, PrinterModel::xl);

    #if HAS_EXTENDED_PRINTER_TYPE_AUTODETECT()
        const bool autodetect_printer_type = config_store().extended_printer_type_autodetect.get();
    #else
        constexpr bool autodetect_printer_type = true;
    #endif
        // Probe for the XL-CAN bridge on first boot; the result determines
        // whether this is an XLS (bridge present) or plain XL (absent). On XLS
        // the bridge is brought to app mode here before the standard
        // PuppyBootstrap loop, mirroring the xBE → INDX_HEAD bring-up above.
        // On plain XL the bridge and tool-offset-sensor stay disabled.
        if (first_run) {
            BootloaderProtocol bootloader_protocol { PuppyModbus::share_buffer().data() };
            xl_can.set_enabled(xl_can_probe(bootloader_protocol));
            xl_type_detection_result = XLTypeDetectionResult::ok;
        }
        if (first_run && !autodetect_printer_type) {
            if ((config_store().extended_printer_type.get() == xls_index) && !xl_can.is_enabled()) {
                log_info(Puppies, "XL-CAN absent: Printer type mismatch unchanged (manual selection)");
                xl_type_detection_result = XLTypeDetectionResult::manual_xls_mismatch;
            } else if ((config_store().extended_printer_type.get() == xl_index) && xl_can.is_enabled()) {
                log_info(Puppies, "XL-CAN detected: Printer type mismatch unchanged (manual selection)");
                xl_type_detection_result = XLTypeDetectionResult::manual_xl_mismatch;
            }
        }
        if (xl_can.is_enabled() && (first_run || xl_can_requires_reset)) {
            {
                BootloaderProtocol bootloader_protocol { PuppyModbus::share_buffer().data() };
                xl_can_bootstrap(bootloader_protocol);
            }
            xl_can_verify_running(bus);
            // Bridge enters app with PC13 LOW (hal::mmu::init) = MB reset
            // edge network disarmed. Arming happens inside puppy bootstrap:
            // write_dock_reset_pin() holds the MODULAR_BED H write for
            // mb_reset_arm_hold_ms before the reset edge, on every round.
            xl_can_requires_reset = false;

    #if HAS_PUPPY_BOOTSTRAP()
            if (first_run) {
                if (config_store().extended_printer_type.get() != xls_index && autodetect_printer_type) {
                    // Do NOT set the printer type here - we're in a bootstrap retry loop, wait for the final result
                    // Setting the printer type handled by the reader
                    xl_type_detection_result = XLTypeDetectionResult::detected_as_xls;
                }
            }
    #endif
        }
#endif

#if HAS_XL_CAN() && HAS_PUPPY_BOOTSTRAP() && HAS_PUPPY_MODULARBED()
        // Bridge absent on first run: determine variant via MB reset controllability check,
        // or trust the stored type when it already says XL.
        if (first_run && !xl_can.is_enabled() && autodetect_printer_type) {
            if (config_store().extended_printer_type.get() == xl_index) {
                // Steady-state plain XL boot: trust the stored type, skip the check.
                log_info(Puppies, "Bridge absent, stored type is XL — no controllability check");
            } else {
                // Stored type is XLS (or unknown default): need to verify the reset line.
                const PuppyBootstrap::MbResetCheck check = puppy_bootstrap.check_mb_reset_controllable();
                switch (check) {
                case PuppyBootstrap::MbResetCheck::controlled:
                    // Master GPIO controls MB reset → genuine plain XL.
                    log_info(Puppies, "MB reset controllability: controlled — setting printer type to XL");

                    // Do NOT set the printer type here - we're in a bootstrap retry loop, wait for the final result
                    // Setting the printer type handled by the reader
                    xl_type_detection_result = XLTypeDetectionResult::detected_as_xl;
                    break;
                case PuppyBootstrap::MbResetCheck::uncontrolled:
                    // Reset line not reaching MB → XLS with dead/unplugged bridge.
                    log_info(Puppies, "MB reset controllability: uncontrolled — check XL-CAN cabling");
                    xl_type_detection_result = XLTypeDetectionResult::wiring_suspected;
                    // Keep stored type; boot continues without bridge.
                    break;
                case PuppyBootstrap::MbResetCheck::no_mb:
                    // No MB found; normal bootstrap will fatal with PUPPY_NOT_RESPONDING.
                    log_info(Puppies, "MB reset controllability: no MB found");
                    break;
                }
            }
        }
#endif

#if HAS_PUPPY_BOOTSTRAP()
        // reset and flash the puppies
        log_info(Puppies, "Starting bootstrap");
        const auto bootstrap_result = puppy_bootstrap.run(minimal_puppy_config);

        // once some puppies are detected, consider this minimal puppy config (do no allow disconnection of puppy while running)
        minimal_puppy_config = bootstrap_result;
        // except for the optional puppies, which may fall silent while running
        for (const auto dock : DOCKS) {
            if (is_optional(dock)) {
                minimal_puppy_config.set_dock_free(dock);
            }
        }

    #if HAS_DWARF()
        for (const auto dwarf_dock : DWARFS) {
            auto dwarf_index = to_dwarf_index(dwarf_dock);
            if (dwarf_index < PhysicalToolIndex::count) {
                dwarfs[PhysicalToolIndex::from_raw(dwarf_index)].set_enabled(bootstrap_result.is_dock_occupied(dwarf_dock));
            }
        }
    #endif
    #if HAS_HTCONTROLLER()
        if (bootstrap_result.is_dock_occupied(Dock::HTCONTROLLER)) {
            htcontroller.mark_running();
        } else if (htcontroller.get_presence() != HtController::Presence::absent) {
            // Seen since boot: keep the warning and the retries
            htcontroller.mark_lost();
        }
    #endif
        // No set_enabled() for the bridge here: it is deliberately absent
        // from DOCKS, so is_dock_occupied(Dock::XL_CAN) is always false and
        // would clobber the flag the probe set before puppy bootstrap.

        // wait for puppies to boot up, ensure they are running
        verify_puppies_running(bus);
#endif

        do {
            // do intial scan of puppies to init them
            if (!puppy_initial_scan(bus)) {
                break;
            }

#if HAS_DWARF()
            // select active tool (previously active tool, or first one when starting)
            if (!prusa_toolchanger.init(bus, first_run)) {
                log_error(Puppies, "Unable to select tool, retrying");
                break;
            }
#endif

#if HAS_AC_CONTROLLER()
            if (!wait_for_cyphal_node(bus, ac_controller_wait)) {
                break; // go to puppy recovery
            }
            if (ac_controller.initial_scan(bus) == CommunicationStatus::ERROR) {
                break; // go to puppy recovery
            }
#endif

#if HAS_TOOL_OFFSET_SENSOR()
            if (is_tool_offset_sensor_required()) {
                if (!wait_for_cyphal_node(bus, tool_offset_sensor_wait)) {
                    break; // go to puppy recovery
                }
                tool_offset_sensor.set_enabled(true);
                if (tool_offset_sensor.initial_scan(bus) == CommunicationStatus::ERROR) {
                    break; // go to puppy recovery
                }
            }
#endif

            TaskDeps::provide(TaskDeps::Dependency::puppies_ready);
            first_run = false;
            log_info(Puppies, "Puppies are ready");

#if HAS_DWARF()
            // write current Marlin's state of the E TMC
            for (uint32_t last_keep_alive_ms = ticks_ms(); !TaskDeps::check(TaskDeps::Dependency::default_task_ready);) {
                keep_modbus_puppies_alive(bus, last_keep_alive_ms);
                freertos::delay(10);
            }
            stepperE0.push();
#endif

            // now run puppy main loop
            puppy_task_loop(bus
#if HAS_HTCONTROLLER()
                ,
                puppy_bootstrap
#endif
            );
        } while (false);

        if (stop_request) {
            // stop of puppy task was requested, stop here gracefully, without holding any mutexes and such
            osThreadSuspend(nullptr);
        }

        log_error(Puppies, "Communication error, going to recovery puppies");
#if HAS_PUPPY_BOOTSTRAP()
        if (PuppyBootstrap::any_dock_supports_crash_dump()) {
            osDelay(1300); // give puppies time to finish dumping
        }
#endif
    } while (true);
}

void suspend_puppy_task() {
    // ask puppy thread to stop its execution
    stop_request = true;
}

} // namespace buddy::puppies

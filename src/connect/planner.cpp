#include "planner.hpp"
#include "netdev.h"
#include "printer.hpp"

#include <path_utils.h>
#include <filename_type.hpp>
#include <logging/log.hpp>
#include <transfers/transfer.hpp>
#include <buddy/filesystem.hpp>
#include <buddy/storage.hpp>
#include <option/websocket.h>
#include <general_response.hpp>
#include <wui.h>
#include <netif_settings.h>
#include <config_store/store_instance.hpp>
#if XL_ENCLOSURE_SUPPORT()
    #include <xl_enclosure.hpp>
#endif

#include <option/xbuddy_extension_variant.h>
#if XBUDDY_EXTENSION_VARIANT_IS_STANDARD()
    #include <feature/xbuddy_extension/xbuddy_extension.hpp>
    #include <feature/chamber/fan_cooling.hpp>
    #include <marlin_client.hpp>
#endif

#include <option/has_chamber_filtration_api.h>
#if HAS_CHAMBER_FILTRATION_API()
    #include <feature/chamber_filtration/chamber_filtration.hpp>
#endif

#include <alloca.h>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cinttypes>
#include <sys/stat.h>
#include "stat_retry.hpp"
#include <unistd.h>

#include <option/has_side_leds.h>
#include <bsod/bsod.h>
#if HAS_SIDE_LEDS() || defined(UNITTESTS)
    #include <feature/activity_tracker/activity_tracker.hpp>
    #include <leds/side_strip_handler.hpp>
#endif

using http::HeaderOut;
using std::holds_alternative;
using std::is_same_v;
using std::make_tuple;
using std::min;
using std::nullopt;
using std::optional;
using std::tuple;
using std::unique_ptr;
using std::visit;
using transfers::ChangedPath;
#if !WEBSOCKET()
using transfers::Decryptor;
#endif
using transfers::Download;
using transfers::Monitor;
using transfers::Transfer;

using Type = ChangedPath::Type;
using Incident = ChangedPath::Incident;

LOG_COMPONENT_REF(connect);

namespace connect_client {

namespace {

    // A note about time comparisons. We usually subtract now() and some past
    // event, getting the length of the interval. This works fine around
    // wrap-around (because the subtraction will underflow and get to the low-ish
    // real number of milliseconds, which is fine).
    //
    // And our intervals are small. Things happen repeatedly under normal
    // circumstances. If we don't talk to the server for long enough, we schedule
    // an introduction Info event and after sending it, reset all the relevant time
    // values. We don't look at the intervals after the Info event was scheduled,
    // so the fact the intervals are long and might overflow/do weird things is of
    // no consequence.
    //
    // Yes, this is a bit subtle.
    //
    // All timestamps and durations are in milliseconds.

    // iX prefers shorter intervals:
    // * LAN communication, so it's mostly for free.
    // * We wand to avoid delays during pick-up.
#if PRINTER_IS_PRUSA_iX()
    const constexpr Duration TELEMETRY_INTERVAL_LONG = 1000 * 4;
    const constexpr Duration TELEMETRY_INTERVAL_SHORT = 1000;
    const constexpr Duration TELEMETRY_INTERVAL_MIN = 750;
#else
    #if WEBSOCKET()
    // Telemetry every 15 seconds at least.
    const constexpr Duration TELEMETRY_INTERVAL_LONG = 1000 * 15;
    #else
    // #error dead code found by automatic analyses (see BFW-5461)
    // Telemetry every 4 seconds (unlike websocket, we can't receive a command
    // asynchronously).
    const constexpr Duration TELEMETRY_INTERVAL_LONG = 1000 * 5;
    #endif
    // Except when we are printing or processing something, we want it more often.
    const constexpr Duration TELEMETRY_INTERVAL_SHORT = 1000 * 5;
    // Never send more often than this, even if there are changes.
    const constexpr Duration TELEMETRY_INTERVAL_MIN = 1000 * 2;
#endif
    // Make sure to send a full telemetry once in a while, even if there are no
    // relevant changes. That's because the server might forget the telemetry sometimes.
    const constexpr Duration TELEMETRY_INTERVAL_FULL = 1000 * 60 * 5;
    // Wake the loop at least this often, to check for interesting events. This
    // limits the max amoun of one sleep, but we'd produce several in a row if
    // we need that.
    const constexpr Duration LOOP_WAKEUP = 500;
    // If we don't manage to talk to the server for this long, re-init the
    // communication with a new init event.
    const constexpr Duration RECONNECT_AFTER = 1000 * 10;

    // Max number of attempts per specific event before we throw it out of the
    // window. Safety measure, as it may be related to that specific event and
    // we would never recover if the failure is repeateble with it.
    const constexpr uint8_t GIVE_UP_AFTER_ATTEMPTS = 5;

    optional<Duration> since(optional<Timestamp> past_event) {
        // optional::transform would be nice, but it's C++23
        if (past_event.has_value()) {
            // Underflow is OK here
            return now() - *past_event;
        } else {
            return nullopt;
        }
    }

    bool dir_exists(const char *path) {
        struct stat st = {};
        // This could give some false negatives, in practice rare (we don't have permissions, and such).
        return stat_retry(path, &st) == 0 and S_ISDIR(st.st_mode);
    }

    template <class>
    inline constexpr bool always_false_v = false;

    const char *delete_dir(const char *path) {
        int result = rmdir(path);
        if (result == -1) {
            if (errno == EACCES) {
                return "Directory not empty";
            } else {
                return "Error deleting directory";
            }
        }
        return nullptr;
    }

    const char *make_dir(const char *path) {
        if (mkdir(path, 0777) != 0) {
            if (errno == EEXIST) {
                return "Directory already exists";
            } else {
                return "Error creating directory";
            }
        }

        return nullptr;
    }

#if !WEBSOCKET()
    tuple<const char *, uint16_t> host_and_port(const Printer::Config &config, optional<uint16_t> port_override) {
        uint16_t port = config.port;
        if (port == 443 && config.tls) {
            // Go from encrypted to the unencrypted port automatically.
            port = 80;
        }
        if (port_override.has_value()) {
            // Manual override always takes precedence.
            port = *port_override;
        }
        const char *host = config.host;

        return make_tuple(host, port);
    }

    constexpr const char *const enc_prefix = "/f/";
    constexpr const char *const enc_suffix = "/raw";
    const size_t enc_prefix_len = strlen(enc_prefix);
    const size_t enc_suffix_len = strlen(enc_suffix);
    const size_t iv_len = 2 /* Binary->hex conversion*/ * StartEncryptedDownload::BLOCK_SIZE;
    const size_t enc_url_len = enc_prefix_len + enc_suffix_len + iv_len + 1;

    void make_enc_url(char *buffer /* assumed to be at least enc_url_len large */, const Decryptor::Block &iv) {
        strcpy(buffer, enc_prefix);

        for (size_t i = 0; i < iv.size(); i++) {
            sprintf(buffer + enc_prefix_len + 2 * i, "%02hhx", iv[i]);
        }

        buffer[enc_prefix_len + 2 * iv.size()] = '\0';
        strcat(buffer, enc_suffix);
    }
#endif

    Transfer::BeginResult init_transfer(const StartInlineDownload &download) {
        const char *dpath = download.path.path();
        if (!path_allowed(dpath)) {
            return transfers::Storage { "Path not on a writable storage" };
        }

        if (!filename_is_transferrable(dpath)) {
            return transfers::Storage { "Unsupported file type" };
        }

        auto request = Download::Request(download.hash, download.team_id, download.orig_size);

        return Transfer::begin(dpath, std::move(request));
    }

#if !WEBSOCKET()
    Transfer::BeginResult init_transfer(const Printer::Config &config, const StartEncryptedDownload &download) {
        const char *dpath = download.path.path();
        if (!path_allowed(dpath)) {
            return transfers::Storage { "Path not on a writable storage" };
        }

        if (!filename_is_transferrable(dpath)) {
            return transfers::Storage { "Unsupported file type" };
        }

        const auto [host, port] = host_and_port(config, download.port);

        char *path = nullptr;
        unique_ptr<Download::EncryptionInfo> encryption;

        path = reinterpret_cast<char *>(alloca(enc_url_len));
        make_enc_url(path, download.iv);
        encryption = make_unique<Download::EncryptionInfo>(download.key, download.iv, download.orig_size);

        auto request = Download::Request(host, port, path, std::move(encryption));

        return Transfer::begin(dpath, std::move(request));
    }
#endif

    bool command_is_error_whitelisted(const Command &command) {
        return holds_alternative<SendInfo>(command.command_data) || holds_alternative<SetToken>(command.command_data) || holds_alternative<ResetPrinter>(command.command_data) || holds_alternative<SendStateInfo>(command.command_data);
    }

    const char *set_hostname(const char *new_hostname) {
        if (strlen(new_hostname) > HOSTNAME_LEN) {
            return "Hostname too long";
        }

        if (strcmp(config_store().hostname.get_c_str(), new_hostname) != 0) {
            log_info(connect, "Changing hostname to: %s", new_hostname);
            config_store().hostname.set(new_hostname);
            notify_reconfigure();
        }
        return nullptr;
    }
} // namespace

const char *to_str(EventType event) {
    switch (event) {
    case EventType::Info:
        return "INFO";
    case EventType::Accepted:
        return "ACCEPTED";
    case EventType::Rejected:
        return "REJECTED";
    case EventType::JobInfo:
        return "JOB_INFO";
    case EventType::FileInfo:
        return "FILE_INFO";
    case EventType::TransferInfo:
        return "TRANSFER_INFO";
    case EventType::Finished:
        return "FINISHED";
    case EventType::Failed:
        return "FAILED";
    case EventType::TransferStopped:
        return "TRANSFER_STOPPED";
    case EventType::TransferAborted:
        return "TRANSFER_ABORTED";
    case EventType::TransferFinished:
        return "TRANSFER_FINISHED";
    case EventType::FileChanged:
        return "FILE_CHANGED";
    case EventType::CancelableChanged:
        return "CANCELABLE_CHANGED";
    case EventType::StateChanged:
        return "STATE_CHANGED";
    default:
        debug_assert(false);
        return "???";
    }
}

const char *to_str(MachineReason reason) {
    switch (reason) {
    case MachineReason::None:
        // Not actually rendered, just to cover the case.
        return "";
    case MachineReason::TransferInProgress:
        return "TRANSFER_IN_PROGRESS";
    case MachineReason::FileExists:
        return "FILE_EXISTS";
    case MachineReason::StorageFailure:
        return "STORAGE_FAILURE";
    case MachineReason::NotReady:
        return "NOT_READY";
    case MachineReason::NetworkFailure:
        return "NETWORK_FAILURE";
    }

    debug_assert(false);
    return "???";
}

Planner::Planner(Printer &printer)
    : printer(printer) {
    reset();

    // Prevent emiting a state changed to IDLE on boot.
    Printer::Params dummy_params(nullopt);
    dummy_params.state.device_state = printer_state::DeviceState::Idle;
    state_info.set_hash(dummy_params.state_fingerprint());
    state_info.mark_clean();
    telemetry_changes.mark_dirty();
}

void Planner::reset() {
    // Will trigger an Info message on the next one.
    info_changes.mark_dirty();
    cancellable_objects.mark_clean();
    last_telemetry = nullopt;
    telemetry_changes.mark_dirty();
    cooldown.reset();
    perform_cooldown = false;
    failed_attempts = 0;
    // Better be careful about ignoring a retransmit after this. We may be
    // getting it because the server didn't get our answer (the service we've
    // connected crashed, or it got lost, etc).
    last_command_id = nullopt;

    // Don't keep IDs across possible server changes.
    print_start_cmd = nullopt;
    transfer_start_cmd = nullopt;
    print_start_job_id = nullopt;
}

void Planner::reset_telemetry() {
    last_telemetry = nullopt;
    telemetry_changes.mark_dirty();
}

Sleep Planner::sleep(Duration amount, http::Connection *wake_on_readable, bool cooldown) {
    if (!can_receive_command()) {
        // We don't want to cut the sleep short in case there is a command waiting but we can't receive it.
        wake_on_readable = nullptr;
    }

    // Don't do anything "extra" in error screen.
    if (printer.is_in_error()) {
        return Sleep(amount, nullptr, nullptr, wake_on_readable, {});
    }
    // Note for the case where planned_event.has_value():
    //
    // Processing of background command could generate another event that
    // would overwrite this one, which we don't want. We want to send that one
    // out first.
    //
    // Why are we sleeping anyway? Because we have trouble sending it?
    const bool has_event = planned_event.has_value();
    BackgroundCmd *cmd = (background_command.has_value() && !has_event) ? &background_command->command : nullptr;
    // This is not the case for downloads, download-finished events are sent by
    // "passively" watching what is or is not being transferred and the event
    // is generated after the fact anyway. No reason to block downloading for
    // that.
    Transfer *down = transfer.has_value() ? &transfer.value() : nullptr;
    // we don't want to allow moving the gcode file whenever there is a chance
    // something is touching it (though it would fail anyway) and while we need
    // the performance for other things (especially the USB performance).
    //
    // We also don't want to allow it during downloading.
    bool allow_transfer_cleanup = !printer.is_printing() && need_transfer_cleanup && !Monitor::instance.id().has_value();

    // While the recovery is blocked on a missing USB it can't make progress;
    // when a cleanup is due, let it run instead for this sleep (skipping the
    // USB storage, whose pending recovery must see its transfers first).
    // Alternate between the two: a persistently failing cleanup would
    // otherwise starve the recovery (and its polling for the USB) forever.
    const bool usb_recovery_pending = transfer_recovery == TransferRecoveryState::WaitingForUSB;
    const bool divert_to_cleanup = usb_recovery_pending && allow_transfer_cleanup && !last_sleep_diverted_to_cleanup;
    last_sleep_diverted_to_cleanup = divert_to_cleanup;
    const bool run_recovery = (transfer_recovery != TransferRecoveryState::Finished) && !cooldown
        && !divert_to_cleanup;

    return Sleep(
        amount,
        cmd,
        down,
        wake_on_readable,
        {
            .cleanup_transfers = allow_transfer_cleanup,
            .cleanup_skip_usb = usb_recovery_pending,
            // We don't want to recover transfers before we get properly
            // connected, maybe we don't have the IP yet or something.
            .run_transfer_recovery = run_recovery,
        });
}

Action Planner::next_action(SharedBuffer &buffer, http::Connection *wake_on_readable) {
    if (perform_cooldown) {
        perform_cooldown = false;
        debug_assert(cooldown.get().has_value());
        return sleep(*cooldown.get(), nullptr, true);
    }

    if (planned_event.has_value()) {
        // Update local hashes for the events that depend on them, so we don't generate them again unnecessarily.
        switch (planned_event->type) {
        case EventType::Info:
            info_changes.set_hash(printer.info_fingerprint());
            break;
        case EventType::StateChanged:
            state_info.set_hash(printer.params().state_fingerprint());
            break;
        default:
            break;
        }
        // We don't take it out yet. Only after it's successfuly sent.
        return *planned_event;
    }

    printer.set_can_start_download(downloads_allowed_by_recovery());
    if (info_changes.set_hash(printer.info_fingerprint())) {
        planned_event = Event {
            EventType::Info,
        };
        return *planned_event;
    }

    const auto params = printer.params();
    if (print_start_cmd.has_value()) {
        const std::optional<uint16_t> current_job_id = params.has_job ? std::make_optional(params.job_id) : std::nullopt;
        if (current_job_id != print_start_job_id) {
            // The CMD id is stale, drop it
            print_start_cmd.reset();
            print_start_job_id.reset();
        }
    }

    auto current_transfer = Monitor::instance.id();

    if (current_transfer.has_value()) {
        // Some transfer (maybe even link one) is running, so it might need cleaning up afterwards.
        need_transfer_cleanup = true;
    }

    if (auto current_transfer = Monitor::instance.id(); observed_transfer != current_transfer) {
        auto terminated_transfer = observed_transfer;
        optional<Monitor::Outcome> outcome = terminated_transfer.has_value() ? Monitor::instance.outcome(*terminated_transfer) : nullopt;

        observed_transfer = current_transfer;

        if (outcome.has_value()) {
            // The default value will never be used, it
            // is set only to shut up the compiler about
            // uninitialized use
            EventType type = EventType::Failed;
            MachineReason reason = MachineReason::None;

            switch (*outcome) {
            case Monitor::Outcome::Finished:
                type = EventType::TransferFinished;
                break;
            case Monitor::Outcome::ErrorStorage:
                type = EventType::TransferAborted;
                reason = MachineReason::StorageFailure;
                break;
            case Monitor::Outcome::ErrorNetwork:
                type = EventType::TransferAborted;
                reason = MachineReason::NetworkFailure;
                break;
            case Monitor::Outcome::ErrorOther:
                type = EventType::TransferAborted;
                break;
            case Monitor::Outcome::Stopped:
                type = EventType::TransferStopped;
                break;
            }
            planned_event = Event {
                type,
            };
            // Not nullopt, otherwise we wouldn't get an outcome.
            planned_event->transfer_id = *terminated_transfer;
            planned_event->start_cmd_id = transfer_start_cmd;
            planned_event->machine_reason = reason;
            transfer_start_cmd = nullopt;
            return *planned_event;
        }
        // No info:
        // * It may be out of history
        // * Or there was no transfer to start with, we are changing from nullopt
    }

    auto changed_path_status = ChangedPath::instance.status();
    if (changed_path_status.has_value()) {
        auto &changed_path = *changed_path_status;
        auto buff(buffer.borrow());
        if (buff.has_value()) {
            changed_path.consume(reinterpret_cast<char *>(buff->data()), buff->size());

            EventType type = (changed_path.is_file() && changed_path.what_happend() == Incident::Created) ? EventType::FileInfo : EventType::FileChanged;
            planned_event = Event {
                type,
                changed_path.triggered_command_id(),
                nullopt,
                SharedPath(std::move(*buff)),
            };
            planned_event->is_file = changed_path.is_file();
            planned_event->incident = changed_path.what_happend();
            return *planned_event;
        }
    }

    if (state_info.set_hash(params.state_fingerprint())) {
        planned_event = Event {
            EventType::StateChanged,
        };
        return *planned_event;
    }

    if (cancellable_objects.set_hash(printer.cancelable_fingerprint())) {
        planned_event = Event {
            EventType::CancelableChanged,
        };
        return *planned_event;
    }

    if (command_waiting && can_receive_command()) {
        // It's OK to reset it here without any success notification from
        // outside. That's because it'll get set again in the nearest sleep if
        // we lose it.
        command_waiting = false;
        return ReadCommand {};
    }

    const bool printing = printer.is_printing();
    const bool changes = telemetry_changes.set_hash(params.telemetry_fingerprint(!printing));
    const bool want_short = printing || background_command.has_value() || observed_transfer.has_value();
    const Duration telemetry_interval = want_short ? TELEMETRY_INTERVAL_SHORT : TELEMETRY_INTERVAL_LONG;
    const Duration since_telemetry = since(last_telemetry).value_or(TELEMETRY_INTERVAL_FULL * 2 /* "Long enough" */);
    const Duration since_full = since(last_full_telemetry).value_or(TELEMETRY_INTERVAL_FULL * 2);

    const bool send_telemetry = since_telemetry >= TELEMETRY_INTERVAL_MIN && (changes || since_telemetry >= telemetry_interval);
    const bool want_full = changes || since_full >= TELEMETRY_INTERVAL_FULL;

    if (!send_telemetry && transfer.has_value() && transfer->download.has_value()) {
        // This call "consumes" the request, so we won't use it next time.
        // Nevertheless, if the connection fails (we are unable to deliver it),
        // the old download is discarded anyway and a new one is born.
        if (auto request = transfer->download->inline_request(); request.has_value()) {
            return *request;
        }
    }

    if (send_telemetry) {
        last_telemetry_mode = want_full ? SendTelemetry::Mode::Full : SendTelemetry::Mode::Reduced;
        return SendTelemetry { last_telemetry_mode };
    } else {
        // Don't sleep longer than until the next telemetry.
        // But also wake up often enough to check for interesting events.
        debug_assert(telemetry_interval >= since_telemetry);
        Duration sleep_amount = std::min(telemetry_interval - since_telemetry, LOOP_WAKEUP);
        return sleep(sleep_amount, wake_on_readable, false);
    }
}

bool Planner::wants_job_paths() const {
    return planned_event.has_value() && planned_event->type == EventType::JobInfo;
}

bool Planner::can_receive_command() const {
    return !planned_event.has_value();
}

void Planner::action_done(ActionResult result) {
    auto exponential_backoff = [&]() {
        if (const auto since_success = since(last_success); since_success.value_or(0) >= RECONNECT_AFTER && !planned_event.has_value()) {
            // We have talked to the server long time ago (it's probably in
            // a galaxy far far away), so next time we manage to do so,
            // initialize the communication with the Info event again.

            planned_event = Event {
                EventType::Info,
            };
            last_success = nullopt;
            // Similar reasons as within Planner::reset()
            last_command_id = nullopt;
        }

        // Failed to talk to the server. Retry after a while (with a back-off), but otherwise keep stuff the same.
        cooldown.fail();
        perform_cooldown = true;
    };

    auto reset_backoff = [&]() {
        perform_cooldown = false;
        cooldown.reset();
    };

    auto cleanups = [&]() {
        // In case of refused, we also remove the event, won't try to send it again.
        failed_attempts = 0;

        if (planned_event.has_value()) {
            if (planned_event->type == EventType::Info) {
                info_changes.mark_clean();
            } else if (planned_event->type == EventType::CancelableChanged) {
                cancellable_objects.mark_clean();
            } else if (planned_event->type == EventType::StateChanged) {
                state_info.mark_clean();
            }
            // Enforce telemetry now. We may get a new command with it.
            // Websocket still need this, even tho commands can come independently from telemetry,
            // because the telemetry might change as a result of the event, that was finished.
            last_telemetry = nullopt;
        } else {
            const Timestamp n = now();
            last_telemetry = n;
            if (last_telemetry_mode == SendTelemetry::Mode::Full) {
                last_full_telemetry = n;
                telemetry_changes.mark_clean();
            }
        }
        planned_event.reset();
    };

    switch (result) {
    case ActionResult::Refused:
        cleanups();
        exponential_backoff();
        break;
    case ActionResult::RefusedFast:
        cleanups();
        reset_backoff();
        break;
    case ActionResult::Ok: {
        const Timestamp n = now();
        last_success = n;
        reset_backoff();
        cleanups();
        break;
    }
    case ActionResult::Failed:
        if (++failed_attempts >= GIVE_UP_AFTER_ATTEMPTS) {
            // Give up after too many failed attemts when trying to send the
            // same thing. The failure may be related to the specific event in
            // some way (we have seen a "payload too large" error from the
            // server, for example, which, due to our limitations, we are
            // unable to distinguish from just a network error while sending
            // the data), so avoid some kind of infinite loop/blocked state.
            if (planned_event.has_value() && planned_event->type != EventType::Info) {
                cleanups();
                // We have *failed* to deliver the answer to that, so don't
                // assume the command is handled.
                last_command_id = nullopt;
            }
            failed_attempts = 0;
        }

        exponential_backoff();
        break;
    }
}

void Planner::command(const Command &command, const UnknownCommand &) {
    planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Unknown command" };
}

void Planner::command(const Command &command, const BrokenCommand &c) {
    planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, c.reason };
}

void Planner::command(const Command &command, const GcodeTooLarge &) {
    planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "GCode too large" };
}

void Planner::command(const Command &command, const ProcessingOtherCommand &) {
    planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Processing other command" };
}

void Planner::command(const Command &command, const Gcode &gcode) {
    background_command = BackgroundCommand {
        command.id,
        BackgroundGcodeContent(gcode.gcode, gcode.size),
    };
    planned_event = Event { EventType::Accepted, command.id };
}

#define JC(CMD, REASON)                                                                                   \
    void Planner::command(const Command &command, const CMD##Print &) {                                   \
        if (printer.job_control(Printer::JobControl::CMD)) {                                              \
            planned_event = Event { EventType::Finished, command.id };                                    \
        } else {                                                                                          \
            planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, REASON }; \
        }                                                                                                 \
    }

JC(Pause, "No print to pause")
JC(Resume, "No paused print to resume")
JC(Stop, "No print to stop")

void Planner::command(const Command &command, const StartPrint &params) {
    const char *path = params.path.path();

    const char *reason = nullptr;
    if (!path_allowed(path)) {
        reason = "Forbidden path";
    } else if (!printer.is_valid_file_or_transfer(path)) {
        reason = "File not found";
    }

    if (reason != nullptr) {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, reason };
        return;
    }

    Printer::StartPrintResult result = printer.start_print(path, params.tool_mapping);
    if (!result.has_value()) {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, result.error() };
        return;
    }

    uint16_t job_id = result.value();
    print_start_cmd = command.id;
    print_start_job_id = job_id;
    planned_event = Event { EventType::JobInfo, command.id };
    // Note: We let job_id be empty here and that disables the "check" for
    // the same job. If we included it, the server would immediately ask
    // for the JobInfo again.
    planned_event->start_cmd_id = command.id;
}

void Planner::command(const Command &command, const SendInfo &) {
    planned_event = Event {
        EventType::Info,
        command.id,
    };
}

void Planner::command(const Command &command, const SendJobInfo &params) {
    planned_event = Event {
        EventType::JobInfo,
        command.id,
        params.job_id,
    };
    planned_event->start_cmd_id = print_start_cmd;
}

void Planner::command(const Command &command, const SendFileInfo &params) {
    if (path_allowed(params.path.path())) {
        planned_event = Event {
            EventType::FileInfo,
            command.id,
            nullopt, // job_id
            params.path,
        };
    } else {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Forbidden path" };
    }
}

void Planner::command(const Command &command, const SendTransferInfo &) {
    planned_event = Event {
        EventType::TransferInfo,
        command.id,
    };
    planned_event->start_cmd_id = transfer_start_cmd;
}

void Planner::command(const Command &command, const SetPrinterReady &) {
    auto result = printer.set_ready(true) ? EventType::StateChanged : EventType::Rejected;
    const char *reason = (result == EventType::Rejected) ? "Can't set ready now" : nullptr;
    planned_event = Event { result, command.id, nullopt, nullopt, nullopt, reason };
}

void Planner::command(const Command &command, const CancelPrinterReady &) {
    bool ok = printer.set_ready(false);
    // Setting _not_ ready can't fail.
    debug_assert(ok);
    (void)ok; // Avoid warnging when asserts are disabled.
    planned_event = Event { EventType::Finished, command.id };
}

void Planner::command(const Command &command, const SetPrinterIdle &) {
    auto result = printer.set_idle() ? EventType::Finished : EventType::Rejected;
    const char *reason = (result == EventType::Rejected) ? "Can't set idle now" : nullptr;
    planned_event = Event { result, command.id, nullopt, nullopt, nullopt, reason };
}

void Planner::command(const Command &, const ProcessingThisCommand &) {
    // Unreachable:
    // * In case we are processing this command, this is handled one level up
    //   (because we don't want to hit the safety checks there).
    // * It can't happen to be generated when we are _not_ processing a
    //   background command.
    debug_assert(0);
}

void Planner::handle_transfer_result(const Command &command, Transfer::BeginResult result) {
    visit([&](auto &&arg) {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (is_same_v<T, transfers::Transfer>) {
            // If there was another download, it wouldn't have succeeded
            // because it wouldn't acquire the transfer slot.
            debug_assert(!this->transfer.has_value());

            this->transfer = Transfer { std::move(arg) };
            planned_event = Event { EventType::TransferInfo, command.id };
            planned_event->start_cmd_id = command.id;
            transfer_start_cmd = command.id;
        } else if constexpr (is_same_v<T, transfers::NoTransferSlot>) {
            planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Another transfer in progress", MachineReason::TransferInProgress };
        } else if constexpr (is_same_v<T, transfers::AlreadyExists>) {
            planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "File already exists", MachineReason::FileExists };
        } else if constexpr (is_same_v<T, transfers::Storage>) {
            planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, arg.msg, MachineReason::StorageFailure };
        } else {
            static_assert(always_false_v<T>, "non-exhaustive visitor!");
        }
    },
        result);
}

void Planner::handle_cancel_object_command(const Command &command, uint16_t object_id, bool set_cancelled) {
#if HAS_CANCEL_OBJECT()
    printer.set_object_cancelled(object_id, set_cancelled);
    // Reset the hash to the current (modified) cancel mask.
    // We don't need to do .renew on the printer, the printer.set_object_cancelled is synchronous (at least for now)
    cancellable_objects.set_hash(printer.cancelable_fingerprint());
    // We confirm the command by sending the current cancellable state
    // (even if it didn't change by this modification - like if it was already canceled, etc)
    planned_event = Event {
        EventType::CancelableChanged,
        command.id,
    };

#else
    // #error dead code found by automatic analyses (see BFW-5461)
    planned_event = Event {
        EventType::Rejected,
        command.id,
    };
    planned_event->reason = "Not supported on this printer type";
#endif
}

void Planner::command(const Command &command, const StartInlineDownload &download) {
    if (download_blocked_by_recovery(download.path.path())) {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Not ready" };
        return;
    }

    auto down_result = init_transfer(download);

    handle_transfer_result(command, std::move(down_result));
}

#if !WEBSOCKET()
void Planner::command(const Command &command, const StartEncryptedDownload &download) {
    // Get the config (we need it for the connection); don't reset the "changed" flag.
    auto [config, config_changed] = printer.config(false);
    if (config_changed) {
        // If the config changed, there's a chance the old server send us a
        // command to download stuff and we would download it from the new one,
        // which a) wouldn't have it, b) we could leak some info to the new
        // server we are not supposed to. Better safe than sorry.
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Switching config" };
        return;
    }

    if (download_blocked_by_recovery(download.path.path())) {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Not ready", MachineReason::NotReady };
        return;
    }

    auto down_result = init_transfer(config, download);

    handle_transfer_result(command, std::move(down_result));
}
#endif

void Planner::command(const Command &command, const DeleteFile &params) {
    const char *path = params.path.path();

    const char *reason = nullptr;
    if (!path_allowed(path)) {
        reason = "Forbidden path";
    } else if (!printer.is_valid_file_or_transfer(path)) {
        reason = "File not found";
    } else if (auto err = printer.delete_file(path); err != nullptr) {
        reason = err;
    }

    if (reason == nullptr) {
        ChangedPath::instance.changed_path(path, Type::File, Incident::Deleted, command.id);
        // The "result" is generated through the FILE_CHANGED event indirectly,
        // so not setting it here.
    } else {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, reason };
    }
}

void Planner::command(const Command &command, const DeleteFolder &params) {
    const char *path = params.path.path();

    const char *reason = nullptr;
    if (!path_allowed(path)) {
        reason = "Forbidden path";
    } else if (!dir_exists(path)) {
        reason = "File not found";
    } else if (auto err = delete_dir(path); err != nullptr) {
        reason = err;
    }

    if (reason == nullptr) {
        ChangedPath::instance.changed_path(path, Type::Folder, Incident::Deleted, command.id);
        // The "result" is generated through the FILE_CHANGED event indirectly,
        // so not setting it here.
    } else {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, reason };
    }
}

void Planner::command(const Command &command, const CreateFolder &params) {
    const char *path = params.path.path();

    const char *reason = nullptr;
    if (!path_allowed(path)) {
        reason = "Forbidden path";
    } else if (auto err = make_dir(path); err != nullptr) {
        reason = err;
    }

    if (reason == nullptr) {
        ChangedPath::instance.changed_path(path, Type::Folder, Incident::Created, command.id);
        // The "result" is generated through the FILE_CHANGED event indirectly,
        // so not setting it here.
    } else {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, reason };
    }
}

void Planner::command(const Command &command, [[maybe_unused]] const StopTransfer &params) {
    const char *reason = nullptr;
    if (!Monitor::instance.signal_stop()) {
        reason = "No transfer in progress";
    }
    if (reason == nullptr) {
        planned_event = { EventType::Finished, command.id };
    } else {
        planned_event = { EventType::Rejected, command.id, nullopt, nullopt, nullopt, reason };
    }
}

void Planner::command(const Command &command, const SetToken &params) {
    printer.init_connect(reinterpret_cast<const char *>(params.token->data()));
    planned_event = { EventType::Finished, command.id };
}

void Planner::command(const Command &command, const ResetPrinter &) {
    printer.reset_printer();

    // We reach this place only if the reset_printer fails to execute (can it?)
    planned_event = { EventType::Rejected, command.id, nullopt, nullopt, nullopt, "Failed to reset" };
}

void Planner::command(const Command &command, const SendStateInfo &) {
    planned_event = { EventType::StateChanged, command.id };
}

void Planner::command(const Command &command, const DialogAction &params) {
    if (const char *error = printer.dialog_action(params.dialog_id, params.response); error != nullptr) {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, error };
    } else {
        planned_event = { EventType::Finished, command.id };
    }
}

void Planner::command(const Command &command, const SetValue &params) {
    const char *err = nullptr;

    auto adjust_nozzle = [&](size_t idx, auto cback) {
        if (idx >= PhysicalToolIndex::count) {
            err = "Tool index out of range";
            return;
        }
        // idx is the physical tool of the 0-based "tools.<N>.*" key
        const auto tool = PhysicalToolIndex::from_raw(idx);
        auto info = printer.params().physical_tools[tool];
        cback(info);
        printer.set_physical_tool_info(tool, info);
    };

    switch (params.name) {
    case connect_client::PropertyName::HostName:
        err = set_hostname(reinterpret_cast<const char *>(get<SharedBorrow>(params.value)->data()));
        break;
#if XL_ENCLOSURE_SUPPORT() && HAS_CHAMBER_FILTRATION_API()
    case connect_client::PropertyName::EnclosureEnabled:
        xl_enclosure.set_enabled(get<bool>(params.value));
        break;
    case connect_client::PropertyName::EnclosurePrintingFiltration:
        config_store().chamber_print_filtration_enable.set(get<bool>(params.value));
        break;
    case connect_client::PropertyName::EnclosurePostPrint:
        config_store().chamber_post_print_filtration_enable.set(get<bool>(params.value));
        break;
    case connect_client::PropertyName::EnclosurePostPrintFiltrationTime: {
        // we recieve it in seconds, but this function expects minutes
        uint32_t raw_value = get<uint32_t>(params.value);
        uint32_t minutes = raw_value / 60;
        if (raw_value % 60 != 0) {
            err = "Value should be whole minutes";
        } else if (minutes >= 1 && minutes <= buddy::ChamberFiltration::max_post_print_filtration_time_min) {
            config_store().chamber_post_print_filtration_duration_min.set(minutes);
        } else {
            err = "Value out of range";
        }
        break;
    }
#endif
    case connect_client::PropertyName::NozzleHighFlow:
        adjust_nozzle(params.idx, [&](auto &info) {
            info.high_flow = get<bool>(params.value);
        });
        break;
    case connect_client::PropertyName::NozzleHardened:
        adjust_nozzle(params.idx, [&](auto &info) {
            info.hardened = get<bool>(params.value);
        });
        break;
    case connect_client::PropertyName::NozzleDiameter:
        adjust_nozzle(params.idx, [&](auto &info) {
            info.nozzle_diameter = get<float>(params.value);
        });
        break;
#if XBUDDY_EXTENSION_VARIANT_IS_STANDARD()
    case connect_client::PropertyName::ChamberTargetTemp: {
        const auto target_temp = get<uint32_t>(params.value);
        const auto gcode_temp = (target_temp == connect_client::Printer::ChamberInfo::target_temp_unset) ? uint32_t { 0 } : target_temp;
        marlin_client::inject(GCodeLiteral("M141 S%g", gcode_temp));
    } break;
    case connect_client::PropertyName::ChamberFanPwmTarget: {
        // Note: cooling fans share PWM control
        const int8_t percent = get<int8_t>(params.value);
        buddy::xbuddy_extension().set_fan_target_pwm(buddy::XBuddyExtension::Fan::cooling_fan_1, percent < 0 ? buddy::XBuddyExtension::FanPWMOrAuto(pwm_auto) : buddy::XBuddyExtension::FanPWM::from_percent(percent));

    } break;
    case connect_client::PropertyName::AddonPower:
        buddy::xbuddy_extension().set_usb_power(get<bool>(params.value));
        break;
#endif
#if HAS_SIDE_LEDS() || defined(UNITTESTS)
    case connect_client::PropertyName::ChamberLedIntensity:
        leds::SideStripHandler::instance().set_max_brightness(static_cast<uint8_t>(get<int8_t>(params.value)) * 255 / 100);
        buddy::ActivityTracker::instance().activity_ping();
        break;
#endif
    }
    if (err != nullptr) {
        planned_event = Event { EventType::Rejected, command.id, nullopt, nullopt, nullopt, err };
    } else {
        planned_event = { EventType::Finished, command.id };
    }
}

void Planner::command(const Command &command, const CancelObject &params) {
    handle_cancel_object_command(command, params.id, true);
}

void Planner::command(const Command &command, const UncancelObject &params) {
    handle_cancel_object_command(command, params.id, false);
}

// FIXME: Handle the case when we are resent a command we are already
// processing for a while. In that case, we want to re-Accept it. Nevertheless,
// we may not be able to parse it again because the background command might be
// holding the shared buffer. Therefore, this must happen on some higher level?
void Planner::command(Command command) {
    // We can get commands only as result of telemetry, not of other things.
    // TODO: We probably want to have some more graceful way to deal with the
    // server sending us the command as a result to something else anyway.

    debug_assert(!planned_event.has_value());
    if (printer.is_in_error() && !command_is_error_whitelisted(command)) {
        planned_event = Event {
            EventType::Rejected,
            command.id,
        };
        planned_event->reason = "Won't accept commands in error state";
        return;
    }

    if (background_command.has_value()) {
        // We are already processing a command.
        // If it's this particular one, we just continue processing it and re-accept it.
        planned_event = Event {
            holds_alternative<ProcessingThisCommand>(command.command_data) ? EventType::Accepted : EventType::Rejected,
            command.id,
        };
        return;
    }

    if (last_command_id == command.id) {
        planned_event = Event {
            EventType::Rejected,
            command.id,
        };
        planned_event->reason = "Won't execute the same command multiple times";
        return;
    }

    last_command_id = command.id;

    visit([&](const auto &arg) {
        this->command(command, arg);
    },
        command.command_data);
}

optional<CommandId> Planner::background_command_id() const {
    if (background_command.has_value()) {
        return background_command->id;
    } else {
        return nullopt;
    }
}

void Planner::background_done(BackgroundResult result) {
    // Function contract, caller not supposed to supply anything else.
    debug_assert(result == BackgroundResult::Success || result == BackgroundResult::Failure);
    // We give out the background task only as part of a sleep and we do so
    // only in case we don't have an event to be sent out.
    debug_assert(!planned_event.has_value());
    // Obviously, it can be done only in case there's one.
    debug_assert(background_command.has_value());
    planned_event = Event {
        result == BackgroundResult::Success ? EventType::Finished : EventType::Failed,
        background_command_id(),
    };
    background_command.reset();
}

bool Planner::downloads_allowed_by_recovery() const {
    // A storage other than USB recovers without USB, so downloads may start
    // even while the USB recovery is still pending; USB-destined downloads are
    // rejected per command by download_blocked_by_recovery(). Checks the
    // actual mount: an unmounted internal storage can't take downloads.
    for (const storage::Mount &mount : storage::mounts()) {
        if (mount.type != storage::Type::usb && filesystem_is_mounted(mount.root)) {
            return true;
        }
    }
    return transfer_recovery != TransferRecoveryState::WaitingForUSB;
}

bool Planner::download_blocked_by_recovery(const char *path) const {
    if (transfer_recovery != TransferRecoveryState::WaitingForUSB) {
        return false;
    }
    // A USB-destined download must wait until the USB transfer recovery
    // resolves: the recovery needs the (single) transfer slot and would be
    // abandoned if a running download held it. Other storages recover
    // independently of USB, so downloads to them may proceed (accepting the
    // residual race of USB appearing while such a download holds the slot).
    return storage::type(path) == storage::Type::usb;
}

void Planner::transfer_recovery_finished(std::optional<const char *> transfer_destination_path) {
    need_transfer_cleanup = true;
    transfer_recovery = TransferRecoveryState::Finished;
    if (!transfer_destination_path.has_value()) {
        log_info(connect, "No transfer to recover");
        return;
    }

    log_info(connect, "Recovering transfer %s", *transfer_destination_path);

    auto recovery_result = Transfer::recover(*transfer_destination_path);
    std::visit([&](auto &&arg) {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, Transfer>) {
            transfer = std::move(arg);
        } else if constexpr (std::is_same_v<T, transfers::NoTransferSlot>) {
            // Can happen: an /internal download may start while the USB
            // recovery is still waiting for the USB (the running transfer is
            // skipped by the search, but it holds the slot). Benign - the
            // recoverable transfer stays in the preserved index and is
            // recovered on the next boot.
            log_error(connect, "No transfer slot available for recovery of a transfer");
        } else if constexpr (std::is_same_v<T, transfers::Storage>) {
            // not really something we can do about this I guess
            log_error(connect, "Storage error during recovery of a transfer: %s", arg.msg);
        } else {
            static_assert(always_false_v<T>, "non-exhaustive visitor!");
        }
    },
        recovery_result);
}

void Planner::download_done(Transfer::State result) {
    // Similar reasons as with background_done
    log_info(connect, "Download done, result %i", static_cast<int>(result));
    debug_assert(transfer.has_value());

    // We do _not_ set the event here. We do so in watching the transfer.
    //
    // But we make sure the observed_transfer is set even if there was no
    // next_event in the meantime or if it was short-circuited.

    observed_transfer = Monitor::instance.id();
    debug_assert(observed_transfer.has_value()); // Because download still holds the slot.
    transfer.reset();
}

void Planner::transfer_cleanup_finished(bool success) {
    // Retry in case of failure.
    need_transfer_cleanup = !success;
}

bool Planner::transfer_chunk(const Download::InlineChunk &chunk) {
    if (transfer.has_value() && transfer->download.has_value()) {
        return transfer->download->inline_chunk(chunk);
    } else {
        // If we have no transfer, it is probably just a stray chunk from
        // before aborting. Blackhole it silently, but don't kill the
        // connection.
        return true;
    }
}

void Planner::transfer_checkpoint() {
    if (transfer.has_value()) {
        transfer->update_backup(true);
    }
}

void Planner::transfer_reset() {
    if (transfer.has_value()) {
        transfer->recoverable_failure(printer.is_printing());
    }
}

} // namespace connect_client

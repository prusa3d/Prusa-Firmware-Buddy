#pragma once

#include "background.hpp"

namespace transfers {
class Transfer;
}

namespace http {
class Connection;
}

namespace connect_client {

class Printer;
class Planner;

// Just make the code a bit more readable by making this distinction.
// Unfortunately, not checked at compile time.
//
// Both are in milliseconds.
using Timestamp = uint32_t;
using Duration = uint32_t;

// Renamed ticks_ms for readability.
Timestamp now();

void sleep_raw(Duration sleep_for);

class Sleep {
public:
    /// Background maintenance to run during the sleep.
    struct Tasks {
        bool cleanup_transfers = false;
        bool cleanup_skip_usb = false;
        bool run_transfer_recovery = false;
    };

private:
    // Non-owning.
    //
    // We would prefer optional<&T>, but that doesn't exist in C++.
    BackgroundCmd *background_cmd;
    transfers::Transfer *transfer;
    http::Connection *wake_on_readable;
    Tasks tasks;

#ifdef UNITTESTS
public:
#else
private:
#endif
    Duration milliseconds;

public:
    Sleep(Duration duration, BackgroundCmd *cmd, transfers::Transfer *transfer, http::Connection *wake_on_readable, Tasks tasks)
        : background_cmd(cmd)
        , transfer(transfer)
        , wake_on_readable(wake_on_readable)
        , tasks(tasks)
        , milliseconds(duration) {}
    static Sleep idle(Duration sleep_for);
    /// Sleeps up to the given time, processing any background tasks if possible.
    ///
    /// May terminate sooner if there's a reason to believe some situation has
    /// changed.
    void perform(Printer &printer, Planner &planner);
};

} // namespace connect_client

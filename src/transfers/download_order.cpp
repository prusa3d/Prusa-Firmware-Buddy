#include "download_order.hpp"

#include <common/bsod.h>
#include <logging/log.hpp>

LOG_COMPONENT_REF(transfers);

namespace transfers {

PlainGcodeDownloadOrder::PlainGcodeDownloadOrder(const PartialFile &file) {
    if (file.has_valid_tail(TailSize)) {
        state = State::DownloadingBody;
    } else {
        state = State::DownloadingTail;
    }
}

DownloadOrderAction PlainGcodeDownloadOrder::step(const PartialFile &file) {
    switch (state) {
    case State::DownloadingTail:
        if (file.has_valid_tail(TailSize)) {
            state = State::DownloadingBody;
            return DownloadOrderAction::RangeJump;
        }
        return DownloadOrderAction::Continue;
    case State::DownloadingBody:
        if (file.final_size() == file.get_state().get_valid_size()) {
            return DownloadOrderAction::Finished;
        } else {
            return DownloadOrderAction::Continue;
        }
    default:
        fatal_error("unhandled state", "download");
    }
}

size_t PlainGcodeDownloadOrder::get_next_offset(const PartialFile &file) const {
    switch (state) {
    case State::DownloadingBody: {
        auto head = file.get_valid_head();
        return head.has_value() ? head->end : 0;
    }
    case State::DownloadingTail: {
        auto tail = file.get_valid_tail();
        log_info(transfers, "returning offset for tail: %i, %u, %u", tail.has_value(), tail ? tail->start : 0, tail ? tail->end : 0);
        return tail.has_value() ? tail->end : file.final_size() - TailSize;
    }
    default:
        fatal_error("unhandled state", "download");
    }
}

DownloadOrderAction GenericFileDownloadOrder::step(const PartialFile &file) {
    if (file.final_size() == file.get_state().get_valid_size()) {
        return DownloadOrderAction::Finished;
    } else {
        return DownloadOrderAction::Continue;
    }
}

size_t GenericFileDownloadOrder::get_next_offset(const PartialFile &file) const {
    auto head = file.get_valid_head();
    return head ? head->end : 0;
}

DownloadRange next_download_range(const DownloadOrder &order, const PartialFile &file) {
    uint32_t position = std::visit([&](auto &&arg) { return arg.get_next_offset(file); }, order);
    position = position / PartialFile::SECTOR_SIZE * PartialFile::SECTOR_SIZE; // ensure we start at a sector boundary

    std::optional<uint32_t> end_range;
    if (auto tail = file.get_valid_tail(); tail.has_value()) {
        if (tail->end == file.final_size() && position < tail->start) {
            // We can request not until the end of file, but until the
            // beginning of the tail - we'll stop there and have the complete
            // file by then (the tail is already all the way to the end).
            //
            // Note: end_range is _inclusive_ in the http (eg. range 0-4 will
            // return 5 bytes).
            debug_assert(tail->start % PartialFile::SECTOR_SIZE == 0);
            end_range = tail->start - 1;
        }
    }

    return { .start = position, .end = end_range };
}

} // namespace transfers

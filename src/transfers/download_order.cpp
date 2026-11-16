/// @file
#include "download_order.hpp"

#include <bsod/bsod.h>
#include <logging/log.hpp>

LOG_COMPONENT_REF(transfers);

namespace transfers {

namespace {

    /// USB writes complete in order, so a tail starts where its request did and reaching the end of
    /// the file means the reader's whole tail is present. Ending the tail phase on any tail that
    /// reaches the end keeps a shorter one, should it ever occur, from re-requesting the last sector
    /// forever; that download previews only once complete.
    bool tail_reaches_end(const PartialFile::State &state) {
        return state.valid_tail.has_value() && state.valid_tail->end == state.total_size;
    }

} // namespace

PlainGcodeDownloadOrder::PlainGcodeDownloadOrder(const PartialFile &file)
    : state(tail_reaches_end(file.get_state()) ? State::DownloadingBody : State::DownloadingTail) {}

DownloadOrderAction PlainGcodeDownloadOrder::step(const PartialFile &file) {
    switch (state) {
    case State::DownloadingTail:
        if (tail_reaches_end(file.get_state())) {
            state = State::DownloadingBody;
            return DownloadOrderAction::RangeJump;
        }
        return DownloadOrderAction::Continue;
    case State::DownloadingBody:
        return file.get_state().fully_valid() ? DownloadOrderAction::Finished : DownloadOrderAction::Continue;
    }
    bsod_unreachable();
}

size_t PlainGcodeDownloadOrder::get_next_offset(const PartialFile &file) const {
    const PartialFile::State file_state = file.get_state();
    switch (state) {
    case State::DownloadingBody:
        return file_state.valid_head.has_value() ? file_state.valid_head->end : 0;
    case State::DownloadingTail: {
        const auto &tail = file_state.valid_tail;
        const size_t offset = tail.has_value() ? tail->end : file_state.total_size - plain_gcode_metadata::tail_bytes;
        log_info(transfers, "returning offset for tail: %i, %zu, %zu -> %zu", tail.has_value(), tail ? tail->start : 0, tail ? tail->end : 0, offset);
        return offset;
    }
    }
    bsod_unreachable();
}

DownloadOrderAction GenericFileDownloadOrder::step(const PartialFile &file) {
    return file.get_state().fully_valid() ? DownloadOrderAction::Finished : DownloadOrderAction::Continue;
}

size_t GenericFileDownloadOrder::get_next_offset(const PartialFile &file) const {
    const auto head = file.get_valid_head();
    return head.has_value() ? head->end : 0;
}

DownloadRange next_download_range(const DownloadOrder &order, const PartialFile &file) {
    // Every request starts on a sector boundary, as USB writes whole sectors.
    const uint32_t position = std::visit([&](const auto &o) { return o.get_next_offset(file); }, order) / PartialFile::SECTOR_SIZE * PartialFile::SECTOR_SIZE;

    const PartialFile::State file_state = file.get_state();
    const auto &tail = file_state.valid_tail;
    if (!tail.has_value() || tail->end != file_state.total_size || position >= tail->start) {
        return { .start = position, .end = std::nullopt };
    }

    // The tail already reaches the end of the file, so the download is complete where the tail begins.
    debug_assert(tail->start % PartialFile::SECTOR_SIZE == 0);
    return { .start = position, .end = tail->start - 1 };
}

} // namespace transfers

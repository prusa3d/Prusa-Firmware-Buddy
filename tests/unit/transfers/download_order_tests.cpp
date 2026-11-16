/// @file
#include <transfers/download_order.hpp>

#include <common/gcode/plain_gcode_metadata_limits.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <optional>
#include <variant>
#include <vector>

using namespace transfers;

namespace {

/// Size of a real 8.4 MB plain gcode that waited for its whole download.
constexpr size_t file_size = 8'417'407;

constexpr size_t head_bytes = plain_gcode_metadata::head_bytes;
constexpr size_t tail_bytes = plain_gcode_metadata::tail_bytes;

/// Start of the reader's tail, rounded down to a sector. A literal, so the test does not share the
/// rounding it checks.
constexpr size_t tail_start = 8'342'016;
static_assert(tail_start == (file_size - tail_bytes) / PartialFile::SECTOR_SIZE * PartialFile::SECTOR_SIZE);

/// End of a tail interrupted by a power loss, and where its resumed request starts (sector-aligned).
constexpr size_t interrupted_tail_end = file_size - 10'240;
constexpr size_t resumed_tail_request = 8'407'040;
static_assert(resumed_tail_request == interrupted_tail_end / PartialFile::SECTOR_SIZE * PartialFile::SECTOR_SIZE);

/// PartialFile whose data arrives through receive(); only the valid-part bookkeeping is real.
class TestPartialFile final : public PartialFile {
public:
    explicit TestPartialFile(State initial)
        : PartialFile(initial) {}

    void receive(size_t start, size_t end) {
        extend_valid_part({ .start = start, .end = end });
    }

    bool supports_random_write() const override { return true; }
    bool seek(size_t) override { return true; }
    size_t tell() override { return 0; }
    bool write(const uint8_t *, size_t) override { return true; }
    bool sync() override { return true; }
    void release_file() override {}
    BufferPeek get_current_buffer(bool) override { return WouldBlock {}; }
    bool advance_written(size_t) override { return true; }
};

/// The reader's own printability rule, with a range present when it lies inside a valid part (as
/// GcodeReaderCommon::range_valid() judges a transfer).
bool reader_can_start(const PartialFile::State &state) {
    return plain_gcode_metadata::required_parts_present(state.total_size, [&](size_t start, size_t end) {
        const auto inside = [&](const std::optional<PartialFile::ValidPart> &part) {
            return part.has_value() && start >= part->start && end <= part->end;
        };
        return inside(state.valid_head) || inside(state.valid_tail);
    });
}

struct TransferRun {
    std::vector<DownloadRange> requests;
    /// Valid bytes at the moment the reader could first start; nullopt if it never could.
    std::optional<size_t> valid_bytes_when_ready;
    /// Lowest offset written before the first RangeJump; nullopt if no write preceded one.
    std::optional<size_t> lowest_write_before_jump;
    bool finished = false;
};

/// Models Transfer's download loop: (re)start at next_download_range(), deliver
/// chunk_bytes per storage buffer (the granularity at which valid parts grow), call step() after
/// each, restart on RangeJump and after a download reaches the end of its range.
TransferRun run_transfer(TestPartialFile &file, size_t chunk_bytes) {
    TransferRun run;
    DownloadOrder order = PlainGcodeDownloadOrder(file);
    bool jumped = false;

    const auto note_ready = [&] {
        if (!run.valid_bytes_when_ready.has_value() && reader_can_start(file.get_state())) {
            run.valid_bytes_when_ready = file.get_state().get_valid_size();
        }
    };
    note_ready();

    // Bounded, so a restart loop fails the test instead of hanging it; correct orders need two.
    for (int restart = 0; restart < 8; ++restart) {
        const DownloadRange range = next_download_range(order, file);
        run.requests.push_back(range);
        const size_t end = range.end.has_value() ? *range.end + 1 : file.final_size();

        for (size_t pos = range.start; pos < end; pos += chunk_bytes) {
            if (!jumped) {
                run.lowest_write_before_jump = std::min(run.lowest_write_before_jump.value_or(pos), pos);
            }
            file.receive(pos, std::min(pos + chunk_bytes, end));
            note_ready();

            const DownloadOrderAction action = std::visit([&](auto &o) { return o.step(file); }, order);
            if (action == DownloadOrderAction::Finished) {
                run.finished = true;
                return run;
            }
            if (action == DownloadOrderAction::RangeJump) {
                jumped = true;
                break;
            }
        }
    }
    return run;
}

PartialFile::State state_with(std::optional<PartialFile::ValidPart> head, std::optional<PartialFile::ValidPart> tail) {
    return { .valid_head = head, .valid_tail = tail, .total_size = file_size };
}

/// Write granularity of the USB storage: one sector on MINI, eight elsewhere.
size_t generate_chunk_bytes() {
    return GENERATE(PartialFile::SECTOR_SIZE, 8 * PartialFile::SECTOR_SIZE);
}

} // namespace

TEST_CASE("Plain gcode download fetches the reader's metadata tail first", "[transfers][download_order]") {
    const size_t chunk_bytes = generate_chunk_bytes();
    TestPartialFile file(state_with(std::nullopt, std::nullopt));
    const TransferRun run = run_transfer(file, chunk_bytes);

    REQUIRE(run.finished);
    CHECK(file.get_state().fully_valid());
    REQUIRE(run.requests.size() == 2);
    CHECK(run.requests[0].start == tail_start);
    CHECK_FALSE(run.requests[0].end.has_value());
    CHECK(run.requests[1].start == 0);
    CHECK(run.requests[1].end == tail_start - 1);

    CHECK(run.lowest_write_before_jump == tail_start);

    // The preview is ready long before the body completes.
    REQUIRE(run.valid_bytes_when_ready.has_value());
    CHECK(*run.valid_bytes_when_ready <= head_bytes + (file_size - tail_start) + chunk_bytes);
}

TEST_CASE("Resumed download completes an interrupted tail", "[transfers][download_order]") {
    const size_t chunk_bytes = generate_chunk_bytes();
    TestPartialFile file(state_with(std::nullopt, PartialFile::ValidPart { tail_start, interrupted_tail_end }));
    const TransferRun run = run_transfer(file, chunk_bytes);

    REQUIRE(run.finished);
    CHECK(file.get_state().fully_valid());
    REQUIRE(run.requests.size() == 2);
    CHECK(run.requests[0].start == resumed_tail_request);
    CHECK(run.requests[1].start == 0);
    CHECK(run.requests[1].end == tail_start - 1);
    REQUIRE(run.valid_bytes_when_ready.has_value());
    CHECK(*run.valid_bytes_when_ready <= head_bytes + (file_size - tail_start) + chunk_bytes);
}

TEST_CASE("Resumed mid-body download continues the body", "[transfers][download_order]") {
    const size_t chunk_bytes = generate_chunk_bytes();
    constexpr size_t head_end = 6'000'128;
    TestPartialFile file(state_with(PartialFile::ValidPart { 0, head_end }, PartialFile::ValidPart { tail_start, file_size }));
    const TransferRun run = run_transfer(file, chunk_bytes);

    REQUIRE(run.finished);
    CHECK(file.get_state().fully_valid());
    REQUIRE(run.requests.size() == 1);
    CHECK(run.requests[0].start == head_end);
    CHECK(run.requests[0].end == tail_start - 1);
}

TEST_CASE("A short tail reaching the end of the file ends the tail phase", "[transfers][download_order]") {
    // Not produced by in-order USB completions; the order must not re-request the last sector forever.
    const size_t chunk_bytes = generate_chunk_bytes();
    constexpr size_t short_tail_start = tail_start + 8 * PartialFile::SECTOR_SIZE;
    TestPartialFile file(state_with(std::nullopt, PartialFile::ValidPart { short_tail_start, interrupted_tail_end }));
    const TransferRun run = run_transfer(file, chunk_bytes);

    REQUIRE(run.finished);
    CHECK(file.get_state().fully_valid());
    REQUIRE(run.requests.size() == 2);
    CHECK(run.requests[0].start == resumed_tail_request);
    CHECK(run.requests[1].start == 0);
    CHECK(run.requests[1].end == short_tail_start - 1);
}

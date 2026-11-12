/// @file
#include <transfers/download.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>

using transfers::Download;
using transfers::DownloadStep;
using transfers::PartialFile;

namespace {

class FakeFile final : public PartialFile {
public:
    explicit FakeFile(size_t size)
        : PartialFile(State { .total_size = size }) {}

    bool supports_random_write() const override { return true; }
    bool seek(size_t) override { return true; }
    size_t tell() override { return 0; }
    bool write(const uint8_t *, size_t) override { return true; }
    bool sync() override { return true; }
    void release_file() override {}
    BufferPeek get_current_buffer(bool) override { return WriteError {}; }
    bool advance_written(size_t) override { return true; }
};

} // namespace

TEST_CASE("Inline download ignores chunks of a different file") {
    Download download(Download::Request("abcdef", 42, 1024), std::make_shared<FakeFile>(1024));
    const auto request = download.inline_request();
    REQUIRE(request.has_value());

    const uint8_t data[] = "G28\n";
    REQUIRE(download.inline_chunk({ request->file_id + 1, sizeof(data), data }));
    REQUIRE(download.step() == DownloadStep::Continue);

    REQUIRE(download.inline_chunk({ request->file_id, sizeof(data), data }));
    REQUIRE(download.step() == DownloadStep::Continue);
}

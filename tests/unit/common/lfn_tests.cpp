#include <catch2/catch_test_macros.hpp>

#include <lfn.h>
#include "ourPosix.hpp"

#include <cstring>
#include <span>
#include <string>
#include <vector>

#include <buddy/filesystem.hpp>

// Tests operate on FAT-like (short-name) paths.
bool filesystem_path_has_short_names(const char *) {
    return true;
}

namespace {

constexpr char sentinel = 0x5a;

// Buffer larger than path_buffer_size, with the tail beyond path_buffer_size
// primed with a sentinel byte, to detect any write past the declared size.
std::vector<char> make_buffer(const char *initial, size_t physical_size) {
    std::vector<char> buf(physical_size, sentinel);
    strcpy(buf.data(), initial);
    return buf;
}

bool sentinel_intact(const std::vector<char> &buf, size_t path_buffer_size) {
    for (size_t i = path_buffer_size; i < buf.size(); i++) {
        if (buf[i] != sentinel) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("get_SFN_path: short name shorter than long name", "[lfn]") {
    testFiles0 = { { "longname12.gco", 0, false } };

    const size_t path_buffer_size = 64;
    std::vector<char> buf = make_buffer("/usb/d/longname12.gco", path_buffer_size + 16);

    get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

    CHECK(std::string(buf.data()) == "/usb/d/longna~00.GCO");
    CHECK(sentinel_intact(buf, path_buffer_size));
}

TEST_CASE("get_SFN_path: short name longer than long name is not copied", "[lfn]") {
    // 23 bytes, longer than the "b" long name and than the buffer can hold.
    testFiles0 = { { "b", 0, false, std::string(23, 'A') } };

    const size_t path_buffer_size = 30;
    std::vector<char> buf = make_buffer("/usb/d/b", path_buffer_size + 20);

    get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

    // Does not fit (7 + 23 + 1 > 30) -> left intact, no overflow.
    CHECK(std::string(buf.data()) == "/usb/d/b");
    CHECK(sentinel_intact(buf, path_buffer_size));
}

TEST_CASE("get_SFN_path: equal length names are still substituted", "[lfn]") {
    testFiles0 = { { "AAAA", 0, false, std::string("BBBB") } };

    const size_t path_buffer_size = 64;
    std::vector<char> buf = make_buffer("/usb/d/AAAA", path_buffer_size + 16);

    get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

    CHECK(std::string(buf.data()) == "/usb/d/BBBB");
    CHECK(sentinel_intact(buf, path_buffer_size));
}

TEST_CASE("get_SFN_path: exact fit boundary", "[lfn]") {
    // "/usb/d/" (7) + "ABCDEFGH" (8) + '\0' (1) == 16
    testFiles0 = { { "name", 0, false, std::string("ABCDEFGH") } };

    SECTION("fits exactly") {
        const size_t path_buffer_size = 16;
        std::vector<char> buf = make_buffer("/usb/d/name", path_buffer_size + 16);

        get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

        CHECK(std::string(buf.data()) == "/usb/d/ABCDEFGH");
        CHECK(sentinel_intact(buf, path_buffer_size));
    }

    SECTION("one byte short") {
        const size_t path_buffer_size = 15;
        std::vector<char> buf = make_buffer("/usb/d/name", path_buffer_size + 16);

        get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

        CHECK(std::string(buf.data()) == "/usb/d/name");
        CHECK(sentinel_intact(buf, path_buffer_size));
    }
}

TEST_CASE("get_SFN_path: file not found keeps path intact", "[lfn]") {
    testFiles0 = {};

    const size_t path_buffer_size = 64;
    std::vector<char> buf = make_buffer("/usb/d/missing.gco", path_buffer_size + 16);

    get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

    CHECK(std::string(buf.data()) == "/usb/d/missing.gco");
    CHECK(sentinel_intact(buf, path_buffer_size));
}

TEST_CASE("resolve_print_path: shared short name keeps the selected long name", "[lfn]") {
    testFiles0 = {
        { "TDK-B66036G0000X187-test1.gcode", 1, false, std::string("TDK-B6~1.GCO") },
        { "TDK-B66036G0000X187-test2.gcode", 2, false, std::string("TDK-B6~1.GCO") },
        { "TDK-B66036G0000X187-test3.gcode", 3, false, std::string("TDK-B6~1.GCO") },
    };

    char open_path[160];
    strcpy(open_path, "/usb/TDK-B66036G0000X187-test2.gcode");
    char sfn[64];
    char lfn[160];

    CHECK(resolve_print_path(open_path, std::span<char>(sfn, sizeof(sfn)), lfn, sizeof(lfn)));

    // The path that will be opened is still test2, not the first short-name hit.
    CHECK(std::string(open_path) == "/usb/TDK-B66036G0000X187-test2.gcode");
    CHECK(std::string(lfn) == "TDK-B66036G0000X187-test2.gcode");
    CHECK(std::string(sfn) == "/usb/TDK-B6~1.GCO");
}

TEST_CASE("resolve_print_path: short-name lookup stays on the first short-name hit", "[lfn]") {
    testFiles0 = {
        { "TDK-B66036G0000X187-test1.gcode", 1, false, std::string("TDK-B6~1.GCO") },
        { "TDK-B66036G0000X187-test2.gcode", 2, false, std::string("TDK-B6~1.GCO") },
    };

    char open_path[160];
    strcpy(open_path, "/usb/TDK-B6~1.GCO");
    char sfn[64];
    char lfn[160];

    CHECK(resolve_print_path(open_path, std::span<char>(sfn, sizeof(sfn)), lfn, sizeof(lfn)));

    CHECK(std::string(open_path) == "/usb/TDK-B6~1.GCO");
    CHECK(std::string(lfn) == "TDK-B66036G0000X187-test1.gcode");
    CHECK(std::string(sfn) == "/usb/TDK-B6~1.GCO");
}

TEST_CASE("resolve_print_path: a shared prefix is not a match", "[lfn]") {
    testFiles0 = {
        { "TDK-B66036G0000X187-test1.gcode", 1, false, std::string("TDK-B6~1.GCO") },
        { "TDK-B66036G0000X187-test2.gcode", 2, false, std::string("TDK-B6~1.GCO") },
    };

    char open_path[160];
    strcpy(open_path, "/usb/TDK-B66036G0000X187-test");
    char sfn[160];
    char lfn[160];

    CHECK_FALSE(resolve_print_path(open_path, std::span<char>(sfn, sizeof(sfn)), lfn, sizeof(lfn)));

    CHECK(std::string(open_path) == "/usb/TDK-B66036G0000X187-test");
    CHECK(std::string(lfn) == "TDK-B66036G0000X187-test");
    CHECK(std::string(sfn) == "/usb/TDK-B66036G0000X187-test");
}

TEST_CASE("resolve_print_path: distinct short names stay distinct", "[lfn]") {
    testFiles0 = {
        { "Chess Box - Bottom_0.3mm_PLA_MK3S_16h3m.gcode", 1, false, std::string("CHESSB~1.GCO") },
        { "Chess Box- Top_0.3mm_PLA_MK3S_8h19m.gcode", 2, false, std::string("CHESSB~2.GCO") },
    };

    char open_path[160];
    strcpy(open_path, "/usb/Chess Box- Top_0.3mm_PLA_MK3S_8h19m.gcode");
    char sfn[64];
    char lfn[160];

    CHECK(resolve_print_path(open_path, std::span<char>(sfn, sizeof(sfn)), lfn, sizeof(lfn)));

    CHECK(std::string(lfn) == "Chess Box- Top_0.3mm_PLA_MK3S_8h19m.gcode");
    CHECK(std::string(sfn) == "/usb/CHESSB~2.GCO");
    CHECK(std::string(open_path) == "/usb/Chess Box- Top_0.3mm_PLA_MK3S_8h19m.gcode");
}

TEST_CASE("resolve_print_path: short path that does not fit is left empty", "[lfn]") {
    testFiles0 = {
        { "long-display-name.gcode", 1, false, std::string("ONLYNAME.GCO") },
    };

    char open_path[160];
    strcpy(open_path, "/usb/long-display-name.gcode");
    // "/usb/" (5) + "ONLYNAME.GCO" (12) + NUL needs 18 bytes.
    char sfn[8];
    char lfn[160];

    CHECK(resolve_print_path(open_path, std::span<char>(sfn, sizeof(sfn)), lfn, sizeof(lfn)));

    CHECK(std::string(lfn) == "long-display-name.gcode");
    CHECK(sfn[0] == '\0');
    CHECK(std::string(open_path) == "/usb/long-display-name.gcode");
}

TEST_CASE("get_SFN_path: no slash in path keeps path intact", "[lfn]") {
    testFiles0 = {};

    const size_t path_buffer_size = 64;
    std::vector<char> buf = make_buffer("justname.gco", path_buffer_size + 16);

    get_SFN_path(std::span<char>(buf.data(), path_buffer_size));

    CHECK(std::string(buf.data()) == "justname.gco");
    CHECK(sentinel_intact(buf, path_buffer_size));
}

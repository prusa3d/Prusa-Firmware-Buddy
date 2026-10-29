#include <catch2/catch_test_macros.hpp>

#include <safety/register_image.hpp>

#include <array>
#include <string_view>

namespace {

// Three fake registers standing in for a peripheral
struct FakePeripheral {
    uint32_t control;
    uint32_t mode;
    uint32_t output;
};

} // namespace

TEST_CASE("register image: holds while the masked bits match, whatever the other bits do") {
    FakePeripheral p { .control = 0x0000'0081, .mode = 0x0000'00A0, .output = 0x0000'0400 };
    const std::array<safety::RegisterImage, 3> images { {
        { reinterpret_cast<uintptr_t>(&p.control), 0x0000'0071, 0x0000'0001, "control" }, // bits 0, 4-6
        { reinterpret_cast<uintptr_t>(&p.mode), 0x0000'00F0, 0x0000'00A0, "mode" },
        { reinterpret_cast<uintptr_t>(&p.output), 0x0000'0400, 0x0000'0400, "output" },
    } };

    CHECK(safety::first_mismatch(images) == nullptr);

    p.control |= 0x0000'0F00; // outside the mask
    CHECK(safety::first_mismatch(images) == nullptr);

    p.mode ^= 0x0000'0020; // inside the mask
    const safety::RegisterImage *mismatch = safety::first_mismatch(images);
    REQUIRE(mismatch != nullptr);
    CHECK(mismatch == &images[1]);
    CHECK(std::string_view(mismatch->name) == "mode");
    CHECK(mismatch->read() == 0x0000'0080);

    p.mode ^= 0x0000'0020;
    p.output = 0; // the output level lost its bit
    mismatch = safety::first_mismatch(images);
    REQUIRE(mismatch != nullptr);
    CHECK(mismatch == &images[2]);
}

TEST_CASE("register image: the first mismatch in table order is reported") {
    FakePeripheral p { .control = 0, .mode = 0, .output = 0 };
    const std::array<safety::RegisterImage, 2> images { {
        { reinterpret_cast<uintptr_t>(&p.control), 0x1, 0x1, "control" },
        { reinterpret_cast<uintptr_t>(&p.output), 0x1, 0x1, "output" },
    } };
    CHECK(safety::first_mismatch(images) == &images[0]);
    p.control = 1;
    CHECK(safety::first_mismatch(images) == &images[1]);
}

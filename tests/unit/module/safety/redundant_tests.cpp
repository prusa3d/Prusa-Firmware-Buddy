#include <catch2/catch_test_macros.hpp>

#include <safety/redundant.hpp>

#include <cstring>

namespace {

enum class Mode : uint8_t { Off = 0,
    On = 1,
    Fault = 2 };

// Flips one bit of the object's storage, as a particle would: byte_offset into the object, bit inside the byte
template <typename T>
void flip_bit(safety::Redundant<T> &r, size_t byte_offset, unsigned bit) {
    unsigned char bytes[sizeof(r)];
    std::memcpy(bytes, &r, sizeof(r));
    bytes[byte_offset] ^= static_cast<unsigned char>(1u << bit);
    std::memcpy(&r, bytes, sizeof(r));
}

} // namespace

static_assert(sizeof(safety::Redundant<uint16_t>) == 2 * sizeof(uint16_t));
static_assert(sizeof(safety::Redundant<bool>) == 2);
static_assert(std::is_trivially_copyable_v<safety::Redundant<uint32_t>>);

TEST_CASE("redundant: stores and reads back every supported kind of value") {
    safety::Redundant<uint16_t> faults { 0x0812 };
    CHECK(faults.consistent());
    CHECK(faults.value() == 0x0812);
    CHECK(faults.inverse_value() == 0x0812);

    safety::Redundant<bool> flag { true };
    CHECK(flag.consistent());
    CHECK(flag.value());
    flag.set(false);
    CHECK(flag.consistent());
    CHECK_FALSE(flag.value());

    safety::Redundant<Mode> mode { Mode::Fault };
    CHECK(mode.consistent());
    CHECK(mode.value() == Mode::Fault);

    safety::Redundant<int32_t> signed_value { -123456 };
    CHECK(signed_value.consistent());
    CHECK(signed_value.value() == -123456);

    const int target = 42;
    safety::Redundant<const int *> pointer { &target };
    CHECK(pointer.consistent());
    CHECK(pointer.value() == &target);
    CHECK(*pointer.value() == 42);

    safety::Redundant<uint32_t> empty;
    CHECK(empty.consistent());
    CHECK(empty.value() == 0);
}

TEST_CASE("redundant: a flipped bit in either copy is detected") {
    for (size_t byte = 0; byte < 4; ++byte) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            safety::Redundant<uint16_t> r { 0x5A3C };
            flip_bit(r, byte, bit);
            INFO("byte " << byte << " bit " << bit);
            CHECK_FALSE(r.consistent());
        }
    }
}

TEST_CASE("redundant: the copies name the value each of them holds") {
    safety::Redundant<uint16_t> r { 0x0200 };
    flip_bit(r, 1, 1); // bit 9 of the primary copy: 0x0200 -> 0x0000
    REQUIRE_FALSE(r.consistent());
    CHECK(r.value() == 0x0000);
    CHECK(r.inverse_value() == 0x0200);
    CHECK((r.value() | r.inverse_value()) == 0x0200); // the union an owner takes for a fault latch
}

TEST_CASE("redundant: a flipped bool is still a bool") {
    safety::Redundant<bool> r { true };
    flip_bit(r, 0, 5);
    CHECK_FALSE(r.consistent());
    CHECK((r.value() == true || r.value() == false));
}

TEST_CASE("redundant: the same bit flipped in both copies is not detected") {
    // The known limit: two flips at the same position cancel in the comparison. One flip anywhere is caught.
    safety::Redundant<uint16_t> r { 0x1234 };
    flip_bit(r, 0, 3);
    flip_bit(r, 2, 3);
    CHECK(r.consistent());
    CHECK(r.value() != 0x1234);
}

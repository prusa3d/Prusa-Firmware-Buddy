#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glyph_store.hpp>

#include <array>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace {

constexpr uint8_t GUARD = 0xa5;
constexpr size_t GUARD_SIZE = 8;

// Every byte of every level differs, so a swapped, dropped or misplaced byte shows up
template <size_t PIXEL_SIZE>
std::array<uint32_t, 16> make_palette() {
    std::array<uint32_t, 16> native;
    for (uint32_t i = 0; i < native.size(); ++i) {
        const uint32_t clr = (0x10 + i) | (0x40 + i) << 8 | (0x80 + i) << 16 | (0xc0 + i) << 24;
        native[i] = PIXEL_SIZE == 4 ? clr : clr & ((1u << 8 * PIXEL_SIZE) - 1);
    }
    return native;
}

uint8_t coverage(const std::vector<uint8_t> &bitmap, int pixel) {
    const uint8_t byte = bitmap[pixel / 2];
    return pixel % 2 ? byte & 0x0f : byte >> 4;
}

} // namespace

TEMPLATE_TEST_CASE("Glyph store matches the bitmap layout", "[glyph_store]",
    (std::integral_constant<size_t, 2>), (std::integral_constant<size_t, 3>), (std::integral_constant<size_t, 4>)) {
    constexpr size_t PX = TestType::value;
    const auto native = make_palette<PX>();
    uint8_t seed = 1;

    for (int w = 1; w <= 13; ++w) {
        for (int h = 1; h <= 7; ++h) {
            for (int glyph_cnt = 1; glyph_cnt <= 3; ++glyph_cnt) {
                CAPTURE(PX, w, h, glyph_cnt);
                const size_t glyph_bytes = (w * h + 1) / 2;
                const size_t row_stride = glyph_cnt * w * PX;

                std::vector<std::vector<uint8_t>> bitmaps(glyph_cnt, std::vector<uint8_t>(glyph_bytes));
                for (auto &bitmap : bitmaps) {
                    for (auto &byte : bitmap) {
                        byte = seed;
                        seed = seed * 37 + 11;
                    }
                }

                std::vector<uint8_t> buffer(GUARD_SIZE + row_stride * h + GUARD_SIZE, GUARD);
                std::vector<uint8_t> expected = buffer;
                uint8_t *strip = buffer.data() + GUARD_SIZE;
                for (int g = 0; g < glyph_cnt; ++g) {
                    display::store_glyph<PX>(strip + g * w * PX, row_stride, bitmaps[g].data(), w, h, native);
                    for (int y = 0; y < h; ++y) {
                        for (int x = 0; x < w; ++x) {
                            const uint32_t clr = native[coverage(bitmaps[g], y * w + x)];
                            for (size_t b = 0; b < PX; ++b) {
                                expected[GUARD_SIZE + y * row_stride + (g * w + x) * PX + b] = clr >> 8 * b;
                            }
                        }
                    }
                }
                REQUIRE(buffer == expected);
            }
        }
    }
}

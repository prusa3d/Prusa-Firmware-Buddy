/// @file
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace display {

/// Store one pixel of PIXEL_SIZE bytes from the low bytes of a native colour.
///
/// The display buffer is a byte array, so a 3-byte pixel lands on any alignment; memcpy
/// becomes plain unaligned stores on the Cortex-M4.
template <size_t PIXEL_SIZE>
void store_pixel(uint8_t *dst, uint32_t native_clr) {
    static_assert(PIXEL_SIZE >= 2 && PIXEL_SIZE <= 4, "2 (RGB565), 3 (RGB666) or 4 (unit-test mock) bytes per pixel");
    if constexpr (PIXEL_SIZE == 3) {
        const uint16_t low = native_clr;
        memcpy(dst, &low, sizeof(low));
        dst[2] = native_clr >> 16;
    } else {
        memcpy(dst, &native_clr, PIXEL_SIZE);
    }
}

/// Colour a glyph into a strip of a display buffer.
///
/// The glyph bitmap holds 4 bits of coverage per pixel, first pixel in the high nibble, rows
/// packed without padding - a row of an odd-width glyph starts in the middle of a byte.
/// @param row_stride bytes between vertically adjacent pixels; a strip holding several glyphs
///        side by side is wider than one glyph
/// @param native native colour of each coverage level
template <size_t PIXEL_SIZE>
void store_glyph(uint8_t *top_left, size_t row_stride, const uint8_t *bitmap, int w, int h, std::span<const uint32_t, 16> native) {
    bool low_nibble_next = false;
    uint8_t byte = 0;
    for (int y = 0; y < h; ++y) {
        uint8_t *dst = top_left + y * row_stride;
        for (int x = 0; x < w; ++x, dst += PIXEL_SIZE) {
            if (!low_nibble_next) {
                byte = *bitmap++;
            }
            store_pixel<PIXEL_SIZE>(dst, native[low_nibble_next ? byte & 0x0f : byte >> 4]);
            low_nibble_next = !low_nibble_next;
        }
    }
}

} // namespace display

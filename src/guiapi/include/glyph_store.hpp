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

/// Store two adjacent pixels in as few stores as the pixel size allows: one word for 2-byte
/// pixels, a word and a halfword for 3-byte ones, two words for the 4-byte unit-test mock.
///
/// The colours are or-ed together, so neither may use bits above PIXEL_SIZE bytes.
template <size_t PIXEL_SIZE>
void store_pixel_pair(uint8_t *dst, uint32_t first, uint32_t second) {
    static_assert(PIXEL_SIZE >= 2 && PIXEL_SIZE <= 4, "2 (RGB565), 3 (RGB666) or 4 (unit-test mock) bytes per pixel");
    if constexpr (PIXEL_SIZE == 4) {
        memcpy(dst, &first, sizeof(first));
        memcpy(dst + sizeof(first), &second, sizeof(second));
    } else {
        const uint32_t head = first | (second << (8 * PIXEL_SIZE));
        memcpy(dst, &head, sizeof(head));
        if constexpr (PIXEL_SIZE == 3) {
            const uint16_t tail = second >> 8;
            memcpy(dst + sizeof(head), &tail, sizeof(tail));
        }
    }
}

/// Colour a glyph into a strip of a display buffer.
///
/// The glyph bitmap holds 4 bits of coverage per pixel, first pixel in the high nibble, rows
/// packed without padding - a row of an odd-width glyph starts in the middle of a byte.
/// @param row_stride bytes between vertically adjacent pixels; a strip holding several glyphs
///        side by side is wider than one glyph
/// @param native native colour of each coverage level, using no bits above PIXEL_SIZE bytes
template <size_t PIXEL_SIZE>
void store_glyph(uint8_t *top_left, size_t row_stride, const uint8_t *bitmap, int w, int h, std::span<const uint32_t, 16> native) {
    bool low_nibble_next = false;
    for (int y = 0; y < h; ++y) {
        uint8_t *dst = top_left + y * row_stride;
        int left = w;
        if (low_nibble_next) {
            store_pixel<PIXEL_SIZE>(dst, native[*bitmap++ & 0x0f]);
            dst += PIXEL_SIZE;
            --left;
        }
        for (; left >= 2; left -= 2, dst += 2 * PIXEL_SIZE) {
            const uint8_t byte = *bitmap++;
            store_pixel_pair<PIXEL_SIZE>(dst, native[byte >> 4], native[byte & 0x0f]);
        }
        low_nibble_next = left;
        if (low_nibble_next) {
            store_pixel<PIXEL_SIZE>(dst, native[*bitmap >> 4]);
        }
    }
}

} // namespace display

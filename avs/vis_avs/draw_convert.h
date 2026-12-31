/*
  LICENSE
  -------
Copyright 2005 Nullsoft, Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright notice,
    this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution.

  * Neither the name of Nullsoft nor the names of its contributors may be used to
    endorse or promote products derived from this software without specific prior
    written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef SIMD_MODE_X86_SSE
#include <emmintrin.h>
#endif

namespace draw_convert {

#ifdef SIMD_MODE_X86_SSE
template <bool RGB565>
inline __m128i rgb16_pack4(__m128i pixels) {
    const __m128i red = _mm_and_si128(_mm_srli_epi32(pixels, RGB565 ? 8 : 9),
                                      _mm_set1_epi32(RGB565 ? 0xf800 : 0x7c00));
    const __m128i green = _mm_and_si128(_mm_srli_epi32(pixels, RGB565 ? 5 : 6),
                                        _mm_set1_epi32(RGB565 ? 0x07e0 : 0x03e0));
    const __m128i blue =
        _mm_and_si128(_mm_srli_epi32(pixels, 3), _mm_set1_epi32(0x001f));
    __m128i packed = _mm_or_si128(_mm_or_si128(red, green), blue);
    if (RGB565) {
        packed = _mm_srai_epi32(_mm_slli_epi32(packed, 16), 16);
    }
    return packed;
}
#endif

template <bool RGB565>
inline void rgb0_to_rgb16(uint8_t* dest, const uint8_t* src, size_t count) {
    size_t x = 0;
#ifdef SIMD_MODE_X86_SSE
    for (; count - x >= 8; x += 8) {
        const __m128i a =
            rgb16_pack4<RGB565>(_mm_loadu_si128((const __m128i*)(src + x * 4)));
        const __m128i b =
            rgb16_pack4<RGB565>(_mm_loadu_si128((const __m128i*)(src + x * 4 + 16)));
        _mm_storeu_si128((__m128i*)(dest + x * 2), _mm_packs_epi32(a, b));
    }
    if (count - x >= 4) {
        const __m128i pixels =
            rgb16_pack4<RGB565>(_mm_loadu_si128((const __m128i*)(src + x * 4)));
        _mm_storel_epi64((__m128i*)(dest + x * 2), _mm_packs_epi32(pixels, pixels));
        x += 4;
    }
#endif
    for (; x < count; x++) {
        uint32_t pixel;
        memcpy(&pixel, src + x * 4, sizeof(pixel));
        const uint16_t packed =
            ((pixel >> (RGB565 ? 8 : 9)) & (RGB565 ? 0xf800 : 0x7c00))
            | ((pixel >> (RGB565 ? 5 : 6)) & (RGB565 ? 0x07e0 : 0x03e0))
            | ((pixel >> 3) & 0x001f);
        memcpy(dest + x * 2, &packed, sizeof(packed));
    }
}

inline void rgb0_to_yuv422(uint8_t* dest, const uint8_t* src, size_t count, bool uyvy) {
    // NO_MMX historically selects different coefficients, not just another backend.
#ifdef NO_MMX
    constexpr int shift = 8;
#else
    constexpr int shift = 7;
#endif
    constexpr int divisor = 1 << (8 - shift);
    constexpr int ry = 77 / divisor, gy = 150 / divisor, by = 29 / divisor;
    constexpr int ru = -38 / divisor, gu = -74 / divisor, bu = 112 / divisor;
    constexpr int rv = 110 / divisor, gv = -92 / divisor, bv = -18 / divisor;
    constexpr int offset = 32768 / divisor;
    size_t x = 0;
#ifdef SIMD_MODE_X86_SSE
    const __m128i red = uyvy ? _mm_setr_epi16(ru, ry, rv, ry, ru, ry, rv, ry)
                             : _mm_setr_epi16(ry, ru, ry, rv, ry, ru, ry, rv);
    const __m128i green = uyvy ? _mm_setr_epi16(gu, gy, gv, gy, gu, gy, gv, gy)
                               : _mm_setr_epi16(gy, gu, gy, gv, gy, gu, gy, gv);
    const __m128i blue = uyvy ? _mm_setr_epi16(bu, by, bv, by, bu, by, bv, by)
                              : _mm_setr_epi16(by, bu, by, bv, by, bu, by, bv);
    const __m128i bias =
        uyvy ? _mm_set1_epi32(offset) : _mm_set1_epi32(int32_t(uint32_t(offset) << 16));
    const __m128i mask = _mm_set1_epi32(255);
    for (; count - x >= 4; x += 4) {
        const __m128i pixels = _mm_loadu_si128((const __m128i*)(src + x * 4));
        __m128i r = _mm_and_si128(_mm_srli_epi32(pixels, 16), mask);
        __m128i g = _mm_and_si128(_mm_srli_epi32(pixels, 8), mask);
        __m128i b = _mm_and_si128(pixels, mask);
        r = _mm_packs_epi32(r, r);
        g = _mm_packs_epi32(g, g);
        b = _mm_packs_epi32(b, b);
        r = _mm_mullo_epi16(_mm_unpacklo_epi16(r, r), red);
        g = _mm_mullo_epi16(_mm_unpacklo_epi16(g, g), green);
        b = _mm_mullo_epi16(_mm_unpacklo_epi16(b, b), blue);
        __m128i yuv = _mm_add_epi16(_mm_add_epi16(r, bias), _mm_add_epi16(g, b));
        yuv = _mm_srli_epi16(yuv, shift);
        _mm_storel_epi64((__m128i*)(dest + x * 2),
                         _mm_packus_epi16(yuv, _mm_setzero_si128()));
    }
#endif
    for (; count - x >= 2; x += 2) {
        for (size_t i = 0; i < 2; i++) {
            uint32_t pixel;
            memcpy(&pixel, src + (x + i) * 4, sizeof(pixel));
            const int r = (pixel >> 16) & 255;
            const int g = (pixel >> 8) & 255;
            const int b = pixel & 255;
            dest[(x + i) * 2 + (uyvy ? 1 : 0)] = (ry * r + gy * g + by * b) >> shift;
            dest[(x + i) * 2 + (uyvy ? 0 : 1)] =
                (offset
                 + (i == 0 ? ru * r + gu * g + bu * b : rv * r + gv * g + bv * b))
                >> shift;
        }
    }
}

}  // namespace draw_convert

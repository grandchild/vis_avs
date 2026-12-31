#pragma once

#include "effect_common.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#ifdef SIMD_MODE_X86_SSE
#include <immintrin.h>
#endif

inline int RoundToInt(double value) {
#ifdef SIMD_MODE_X86_SSE
    return _mm_cvtsd_si32(_mm_set_sd(value));
#else
    const double rounded = std::nearbyint(value);
    return rounded >= INT32_MIN && rounded <= INT32_MAX ? int(rounded) : INT32_MIN;
#endif
}

inline int FloorToInt(double value) {
    return value >= INT32_MIN && value < double(INT32_MAX) + 1 ? int(value) : INT32_MIN;
}

inline double Fractional(double value) { return value - FloorToInt(value); }

static inline uint32_t texer2_sample_c(const uint32_t* src,
                                       size_t width,
                                       uint8_t x,
                                       uint8_t y) {
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const unsigned top = (((src[0] >> shift & 255) * (255 - x)) >> 8)
                             + (((src[1] >> shift & 255) * x) >> 8);
        const unsigned bottom = (((src[width] >> shift & 255) * (255 - x)) >> 8)
                                + (((src[width + 1] >> shift & 255) * x) >> 8);
        result |= (((top * (255 - y)) >> 8) + ((bottom * y) >> 8)) << shift;
    }
    return result;
}

static inline uint32_t texer2_blend_c(uint32_t src,
                                      uint32_t dest,
                                      uint32_t color,
                                      unsigned mode,
                                      unsigned alpha,
                                      bool scaled,
                                      bool colorize) {
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const unsigned original = src >> shift & 255;
        const unsigned mask = color >> shift & 255;
        const unsigned d = dest >> shift & 255;
        const unsigned s = scaled || colorize ? original * mask >> 8 : original;
        unsigned value = 0;
        switch (mode) {
            case BLEND_REPLACE: value = s; break;
            case BLEND_ADDITIVE: value = std::min(255u, s + d); break;
            case BLEND_MAXIMUM:
            case BLEND_MINIMUM:
                if (shift == 24) {
                    const unsigned a = scaled ? d : s;
                    const unsigned b = scaled ? s : d;
                    value = int(a ^ 128) > int(b ^ 128) ? (s | d) : 0;
                } else {
                    value = mode == BLEND_MAXIMUM ? std::max(s, d) : std::min(s, d);
                }
                break;
            case BLEND_5050: value = (s + d) >> 1; break;
            case BLEND_SUB1: value = d > s ? d - s : 0; break;
            case BLEND_SUB2: value = s > d ? s - d : 0; break;
            case BLEND_MULTIPLY:
                value = !scaled && colorize ? ((d * original >> 8) * mask >> 8)
                                            : s * d >> 8;
                break;
            case BLEND_ADJUSTABLE:
                value = scaled ? (s * alpha >> 8) + (d * (255 - alpha) >> 8)
                               : (d * alpha + s * (256 - alpha)) >> 8;
                break;
            case BLEND_XOR: value = s ^ d; break;
        }
        result |= value << shift;
    }
    return result;
}

#ifdef SIMD_MODE_X86_SSE
static inline __m128i texer2_multiply_x86v128(__m128i a, __m128i b) {
    const __m128i zero = _mm_setzero_si128();
    const __m128i low = _mm_srli_epi16(
        _mm_mullo_epi16(_mm_unpacklo_epi8(a, zero), _mm_unpacklo_epi8(b, zero)), 8);
    const __m128i high = _mm_srli_epi16(
        _mm_mullo_epi16(_mm_unpackhi_epi8(a, zero), _mm_unpackhi_epi8(b, zero)), 8);
    return _mm_packus_epi16(low, high);
}

static inline __m128i texer2_weight_x86v128(__m128i src,
                                            __m128i dest,
                                            unsigned alpha,
                                            bool scaled) {
    src = _mm_mullo_epi16(src, _mm_set1_epi16(scaled ? alpha : 256 - alpha));
    dest = _mm_mullo_epi16(dest, _mm_set1_epi16(scaled ? 255 - alpha : alpha));
    if (scaled) {
        src = _mm_srli_epi16(src, 8);
        dest = _mm_srli_epi16(dest, 8);
    }
    const __m128i result = _mm_adds_epu16(src, dest);
    return scaled ? result : _mm_srli_epi16(result, 8);
}

static inline __m128i texer2_blend_x86v128(__m128i original,
                                           __m128i dest,
                                           uint32_t color,
                                           unsigned mode,
                                           unsigned alpha,
                                           bool scaled,
                                           bool colorize) {
    const __m128i zero = _mm_setzero_si128();
    const __m128i mask = _mm_set1_epi32(color);
    const __m128i src =
        scaled || colorize ? texer2_multiply_x86v128(original, mask) : original;
    switch (mode) {
        case BLEND_REPLACE: return src;
        case BLEND_ADDITIVE: return _mm_adds_epu8(src, dest);
        case BLEND_MAXIMUM:
        case BLEND_MINIMUM: {
            const __m128i rgb =
                _mm_and_si128(mode == BLEND_MAXIMUM ? _mm_max_epu8(src, dest)
                                                    : _mm_min_epu8(src, dest),
                              _mm_set1_epi32(0x00ffffff));
            // Legacy min/max used an RGB-only inversion mask, even for the alpha byte.
            const __m128i alpha_mask =
                _mm_and_si128(_mm_cmpgt_epi8(scaled ? dest : src, scaled ? src : dest),
                              _mm_set1_epi32(int32_t(0xff000000)));
            return _mm_or_si128(rgb,
                                _mm_and_si128(_mm_or_si128(src, dest), alpha_mask));
        }
        case BLEND_5050:
            return _mm_packus_epi16(
                _mm_srli_epi16(_mm_add_epi16(_mm_unpacklo_epi8(src, zero),
                                             _mm_unpacklo_epi8(dest, zero)),
                               1),
                _mm_srli_epi16(_mm_add_epi16(_mm_unpackhi_epi8(src, zero),
                                             _mm_unpackhi_epi8(dest, zero)),
                               1));
        case BLEND_SUB1: return _mm_subs_epu8(dest, src);
        case BLEND_SUB2: return _mm_subs_epu8(src, dest);
        case BLEND_MULTIPLY:
            return !scaled && colorize
                       ? texer2_multiply_x86v128(
                             texer2_multiply_x86v128(dest, original), mask)
                       : texer2_multiply_x86v128(src, dest);
        case BLEND_ADJUSTABLE:
            return _mm_packus_epi16(texer2_weight_x86v128(_mm_unpacklo_epi8(src, zero),
                                                          _mm_unpacklo_epi8(dest, zero),
                                                          alpha,
                                                          scaled),
                                    texer2_weight_x86v128(_mm_unpackhi_epi8(src, zero),
                                                          _mm_unpackhi_epi8(dest, zero),
                                                          alpha,
                                                          scaled));
        case BLEND_XOR: return _mm_xor_si128(src, dest);
        default: return dest;
    }
}

static inline uint32_t texer2_sample_x86v128(const uint32_t* src,
                                             size_t width,
                                             uint8_t x,
                                             uint8_t y) {
    const __m128i zero = _mm_setzero_si128();
    const __m128i horizontal =
        _mm_set_epi16(x, x, x, x, 255 - x, 255 - x, 255 - x, 255 - x);
    __m128i top = _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i*)src), zero);
    __m128i bottom =
        _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i*)(src + width)), zero);
    top = _mm_srli_epi16(_mm_mullo_epi16(top, horizontal), 8);
    bottom = _mm_srli_epi16(_mm_mullo_epi16(bottom, horizontal), 8);
    top = _mm_add_epi16(top, _mm_srli_si128(top, 8));
    bottom = _mm_add_epi16(bottom, _mm_srli_si128(bottom, 8));
    top = _mm_srli_epi16(_mm_mullo_epi16(top, _mm_set1_epi16(255 - y)), 8);
    bottom = _mm_srli_epi16(_mm_mullo_epi16(bottom, _mm_set1_epi16(y)), 8);
    return uint32_t(
        _mm_cvtsi128_si32(_mm_packus_epi16(_mm_add_epi16(top, bottom), zero)));
}
#endif

static inline uint32_t texer2_sample(const uint32_t* src,
                                     size_t width,
                                     uint8_t x,
                                     uint8_t y) {
#ifdef SIMD_MODE_X86_SSE
    return texer2_sample_x86v128(src, width, x, y);
#else
    return texer2_sample_c(src, width, x, y);
#endif
}

static inline uint32_t texer2_blend(uint32_t src,
                                    uint32_t dest,
                                    uint32_t color,
                                    unsigned mode,
                                    unsigned alpha,
                                    bool scaled,
                                    bool colorize) {
#ifdef SIMD_MODE_X86_SSE
    return uint32_t(_mm_cvtsi128_si32(texer2_blend_x86v128(_mm_cvtsi32_si128(src),
                                                           _mm_cvtsi32_si128(dest),
                                                           color,
                                                           mode,
                                                           alpha,
                                                           scaled,
                                                           colorize)));
#else
    return texer2_blend_c(src, dest, color, mode, alpha, scaled, colorize);
#endif
}

static inline void texer2_blend_row(const uint32_t* src,
                                    uint32_t* dest,
                                    size_t count,
                                    uint32_t color,
                                    unsigned mode,
                                    unsigned alpha,
                                    bool colorize) {
    size_t i = 0;
#ifdef SIMD_MODE_X86_SSE
    for (; count - i >= 4; i += 4) {
        const __m128i pixels =
            texer2_blend_x86v128(_mm_loadu_si128((const __m128i*)(src + i)),
                                 _mm_loadu_si128((const __m128i*)(dest + i)),
                                 color,
                                 mode,
                                 alpha,
                                 false,
                                 colorize);
        _mm_storeu_si128((__m128i*)(dest + i), pixels);
    }
#endif
    for (; i < count; ++i) {
        dest[i] = texer2_blend(src[i], dest[i], color, mode, alpha, false, colorize);
    }
}

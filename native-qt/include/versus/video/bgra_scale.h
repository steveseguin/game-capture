#pragma once

#include "versus/video/aspect_fit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace versus::video::detail {

namespace bilinear {

struct Sample {
    int first;
    int weight;
};

// Keep the original pixel centers and 8-bit fractional weights. At the
// right edge select the second pixel of the last pair, so an eight-byte
// read always stays inside the row. Single-pixel axes repeat their sample.
inline Sample sample(int index, double scale, int extent) {
    if (extent == 1) return {0, 0};
    const double pos = (index + 0.5) * scale - 0.5;
    if (pos <= 0) return {0, 0};
    if (pos >= extent - 1) return {extent - 2, 256};
    const int first = static_cast<int>(pos);
    return {first, static_cast<int>(std::lround((pos - first) * 256.0))};
}

#if defined(_M_X64) || defined(__SSE2__)
// With 2:1 reduction in both directions the center of every
// destination pixel falls exactly between four source samples.
inline __m128i halfPair(const uint8_t *top, const uint8_t *bottom) {
    const auto a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(top));
    const auto b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bottom));
    const auto zero = _mm_setzero_si128();
    const auto left = _mm_add_epi16(_mm_unpacklo_epi8(a, zero), _mm_unpacklo_epi8(b, zero));
    const auto right = _mm_add_epi16(_mm_unpackhi_epi8(a, zero), _mm_unpackhi_epi8(b, zero));
    const auto sum = _mm_add_epi16(_mm_unpacklo_epi64(left, right), _mm_unpackhi_epi64(left, right));
    return _mm_srli_epi16(_mm_add_epi16(sum, _mm_set1_epi16(2)), 2);
}

inline __m128i pixel(const uint8_t *top, const uint8_t *bottom, Sample x, __m128i wy) {
    const auto offset = static_cast<size_t>(x.first) * 4;
    const auto a = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(top + offset));
    const auto b = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(bottom + offset));
    const auto upper = _mm_unpacklo_epi8(a, _mm_setzero_si128());
    const auto lower = _mm_unpacklo_epi8(b, _mm_setzero_si128());
    // Vertical interpolation fits in 16 unsigned bits. Move the result
    // into signed range for the horizontal multiply-add, undoing the
    // bias and rounding just once after both axes.
    const auto vertical = _mm_add_epi16(_mm_slli_epi16(upper, 8),
        _mm_mullo_epi16(_mm_sub_epi16(lower, upper), wy));
    const auto centered = _mm_xor_si128(vertical, _mm_set1_epi16(-32768));
    const auto pairs = _mm_unpacklo_epi16(centered, _mm_srli_si128(centered, 8));
    const auto wx = _mm_set1_epi32((x.weight << 16) | (256 - x.weight));
    const auto sum = _mm_madd_epi16(pairs, wx);
    return _mm_srli_epi32(_mm_add_epi32(sum, _mm_set1_epi32(32768 * 256 + 32768)), 16);
}
#endif

} // namespace bilinear

// Source and destination refer to valid, nonempty BGRA rectangles.
// The destination may be inset inside a padded output frame.
template <bool useSimd = true>
inline void scaleBgraBilinear(const uint8_t *src, int srcW, int srcH, int srcStride,
                              uint8_t *dst, int dstW, int dstH, int dstStride) {
#if defined(_M_X64) || defined(__SSE2__)
    if constexpr (useSimd) {
        if (srcW == 2LL * dstW && srcH == 2LL * dstH && dstW % 4 == 0) {
            for (int y = 0; y < dstH; ++y) {
                const auto *top = src + static_cast<size_t>(y) * 2 * srcStride;
                const auto *bottom = top + srcStride;
                auto *out = dst + static_cast<size_t>(y) * dstStride;
                for (int x = 0; x < dstW; x += 4) {
                    const auto a = bilinear::halfPair(top + 8 * x, bottom + 8 * x);
                    const auto b = bilinear::halfPair(top + 8 * x + 16, bottom + 8 * x + 16);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(out + 4 * x), _mm_packus_epi16(a, b));
                }
            }
            return;
        }
    }
#endif
    const double sx = static_cast<double>(srcW) / dstW;
    const double sy = static_cast<double>(srcH) / dstH;
    thread_local std::vector<bilinear::Sample> columns;
    columns.resize(dstW);
    for (int x = 0; x < dstW; ++x) columns[x] = bilinear::sample(x, sx, srcW);

    for (int y = 0; y < dstH; ++y) {
        const auto row = bilinear::sample(y, sy, srcH);
        const auto *top = src + static_cast<size_t>(row.first) * srcStride;
        const auto *bottom = srcH > 1 ? top + srcStride : top;
        auto *out = dst + static_cast<size_t>(y) * dstStride;
        int x = 0;
#if defined(_M_X64) || defined(__SSE2__)
        if constexpr (useSimd) {
            if (srcW > 1) {
                const auto wy = _mm_set1_epi16(static_cast<int16_t>(row.weight));
                for (; x + 3 < dstW; x += 4) {
                    const auto a = bilinear::pixel(top, bottom, columns[x], wy);
                    const auto b = bilinear::pixel(top, bottom, columns[x + 1], wy);
                    const auto c = bilinear::pixel(top, bottom, columns[x + 2], wy);
                    const auto d = bilinear::pixel(top, bottom, columns[x + 3], wy);
                    const auto bytes = _mm_packus_epi16(_mm_packs_epi32(a, b), _mm_packs_epi32(c, d));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(out + 4 * x), bytes);
                }
            }
        }
#endif
        for (; x < dstW; ++x) {
            const auto col = columns[x];
            const size_t left = static_cast<size_t>(col.first) * 4;
            const size_t right = srcW > 1 ? left + 4 : left;
            for (int c = 0; c < 4; ++c) {
                const int a = top[left + c] * (256 - col.weight) + top[right + c] * col.weight;
                const int b = bottom[left + c] * (256 - col.weight) + bottom[right + c] * col.weight;
                out[4 * x + c] = static_cast<uint8_t>((a * (256 - row.weight) + b * row.weight + 32768) >> 16);
            }
        }
    }
}

inline void blitBgraAspectFit(const uint8_t *src, int srcW, int srcH, int srcStride,
                              uint8_t *dst, int dstW, int dstH, int dstStride,
                              uint8_t blue, uint8_t green, uint8_t red) {
    if (!dst || dstW <= 0 || dstH <= 0 || dstStride / 4 < dstW) return;
    const bool valid = src && srcW > 0 && srcH > 0 && srcStride / 4 >= srcW;
    const auto fit = valid ? computeAspectFitRect(srcW, srcH, dstW, dstH) : AspectFitRect{};

    // Paint just the margins. The entire fitted rectangle, including
    // alpha, will be overwritten by the copy or scaler.
    if (fit.width != dstW || fit.height != dstH) {
        const uint8_t color[] = {blue, green, red, 255};
        for (int y = 0; y < dstH; ++y) {
            auto *row = dst + static_cast<size_t>(y) * dstStride;
            const bool outside = y < fit.y || y >= fit.y + fit.height;
            const int end = outside ? dstW : fit.x;
            for (int x = 0; x < end; ++x) std::memcpy(row + 4 * x, color, 4);
            if (!outside) {
                for (int x = fit.x + fit.width; x < dstW; ++x) std::memcpy(row + 4 * x, color, 4);
            }
        }
    }
    if (!valid) return;

    auto *origin = dst + static_cast<size_t>(fit.y) * dstStride + 4 * fit.x;
    if (srcW == fit.width && srcH == fit.height) {
        for (int y = 0; y < srcH; ++y) {
            std::memcpy(origin + static_cast<size_t>(y) * dstStride,
                        src + static_cast<size_t>(y) * srcStride, static_cast<size_t>(srcW) * 4);
        }
        return;
    }
    scaleBgraBilinear(src, srcW, srcH, srcStride, origin, fit.width, fit.height, dstStride);
}

} // namespace versus::video::detail

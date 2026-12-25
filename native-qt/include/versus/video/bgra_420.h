#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace versus::video::detail {

// Limited-range 8-bit YCbCr. Share coefficients between vector blocks,
// scalar tails and both chroma layouts. Each chroma row sums to zero.
template <bool hd>
struct BgraMatrix {
    static constexpr int yr = hd ? 47 : 66, yg = hd ? 157 : 129, yb = hd ? 16 : 25;
    static constexpr int ur = hd ? -26 : -38, ug = hd ? -86 : -74, ub = 112;
    static constexpr int vr = 112, vg = hd ? -102 : -94, vb = hd ? -10 : -18;

    static uint8_t luma(const uint8_t *p) {
        return static_cast<uint8_t>(((yr * p[2] + yg * p[1] + yb * p[0] + 128) >> 8) + 16);
    }
};

#if defined(_M_X64) || defined(__SSE2__)
namespace bgra420 {

struct Channels {
    __m128i b, g, r;
};

inline Channels loadEight(const uint8_t *pixels) {
    const auto lo = _mm_loadu_si128(reinterpret_cast<const __m128i *>(pixels));
    const auto hi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(pixels + 16));
    const auto mask = _mm_set1_epi32(255);
    return {
        _mm_packs_epi32(_mm_and_si128(lo, mask), _mm_and_si128(hi, mask)),
        _mm_packs_epi32(_mm_and_si128(_mm_srli_epi32(lo, 8), mask), _mm_and_si128(_mm_srli_epi32(hi, 8), mask)),
        _mm_packs_epi32(_mm_and_si128(_mm_srli_epi32(lo, 16), mask), _mm_and_si128(_mm_srli_epi32(hi, 16), mask))
    };
}

// Fold rounding and the output offset into one bias. The final numerator
// fits in an unsigned 16-bit lane, even for saturated chroma.
template <int B, int G, int R, int Offset>
inline __m128i component(const Channels &rgb) {
    const auto b = _mm_mullo_epi16(rgb.b, _mm_set1_epi16(B));
    const auto g = _mm_mullo_epi16(rgb.g, _mm_set1_epi16(G));
    const auto r = _mm_mullo_epi16(rgb.r, _mm_set1_epi16(R));
    const auto bias = _mm_set1_epi16(static_cast<int16_t>(Offset * 256 + 128));
    return _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(b, g), _mm_add_epi16(r, bias)), 8);
}

template <class M>
inline void storeLuma(uint8_t *dst, const Channels &rgb) {
    const auto y = component<M::yb, M::yg, M::yr, 16>(rgb);
    _mm_storel_epi64(reinterpret_cast<__m128i *>(dst), _mm_packus_epi16(y, y));
}

inline __m128i averageBlocks(__m128i top, __m128i bottom) {
    // Sum all four pixels before rounding. Two rounded pairwise averages
    // would change chroma at some edges.
    const auto sums = _mm_madd_epi16(_mm_add_epi16(top, bottom), _mm_set1_epi16(1));
    return _mm_srli_epi16(_mm_add_epi16(_mm_packs_epi32(sums, sums), _mm_set1_epi16(2)), 2);
}

template <bool interleaved, class M>
inline void convertEight(const uint8_t *top, const uint8_t *bottom,
                         uint8_t *yTop, uint8_t *yBottom, uint8_t *u, uint8_t *v) {
    const auto a = loadEight(top);
    const auto b = loadEight(bottom);
    storeLuma<M>(yTop, a);
    storeLuma<M>(yBottom, b);
    const Channels avg{averageBlocks(a.b, b.b), averageBlocks(a.g, b.g), averageBlocks(a.r, b.r)};
    const auto cb = component<M::ub, M::ug, M::ur, 128>(avg);
    const auto cr = component<M::vb, M::vg, M::vr, 128>(avg);
    if constexpr (interleaved) {
        const auto uv = _mm_unpacklo_epi16(cb, cr);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(u), _mm_packus_epi16(uv, uv));
    } else {
        const auto us = _mm_cvtsi128_si32(_mm_packus_epi16(cb, cb));
        const auto vs = _mm_cvtsi128_si32(_mm_packus_epi16(cr, cr));
        std::memcpy(u, &us, 4);
        std::memcpy(v, &vs, 4);
    }
}

} // namespace bgra420
#endif

// Round the 2x2 RGB average before computing U and V.
template <bool interleaved, bool useSimd = true, bool hd = false>
inline void convertPackedBgra420(const uint8_t *pixels, int w, int h,
                                 uint8_t *yPlane, uint8_t *uPlane, uint8_t *vPlane) {
    using M = BgraMatrix<hd>;
    const size_t stride = static_cast<size_t>(w) * 4;
    const size_t chromaStride = interleaved ? w : w / 2;
    int y = 0;
    for (; y + 1 < h; y += 2) {
        const auto *top = pixels + y * stride;
        const auto *bottom = top + stride;
        auto *yTop = yPlane + static_cast<size_t>(y) * w;
        auto *yBottom = yTop + w;
        auto *u = uPlane + (y / 2) * chromaStride;
        auto *v = vPlane + (y / 2) * chromaStride;
        int x = 0;
#if defined(_M_X64) || defined(__SSE2__)
        if constexpr (useSimd) {
            for (; x + 7 < w; x += 8, top += 32, bottom += 32) {
                const int i = interleaved ? x : x / 2;
                bgra420::convertEight<interleaved, M>(top, bottom, yTop + x, yBottom + x, u + i, v + i);
            }
        }
#endif
        for (; x + 1 < w; x += 2, top += 8, bottom += 8) {
            const int b = (top[0] + top[4] + bottom[0] + bottom[4] + 2) / 4;
            const int g = (top[1] + top[5] + bottom[1] + bottom[5] + 2) / 4;
            const int r = (top[2] + top[6] + bottom[2] + bottom[6] + 2) / 4;

            yTop[x] = M::luma(top);
            yTop[x + 1] = M::luma(top + 4);
            yBottom[x] = M::luma(bottom);
            yBottom[x + 1] = M::luma(bottom + 4);
            const int i = interleaved ? x : x / 2;
            u[i] = static_cast<uint8_t>(((M::ur * r + M::ug * g + M::ub * b + 128) >> 8) + 128);
            v[i] = static_cast<uint8_t>(((M::vr * r + M::vg * g + M::vb * b + 128) >> 8) + 128);
        }
        if (x < w) {
            yTop[x] = M::luma(top);
            yBottom[x] = M::luma(bottom);
        }
    }
    if (y < h) {
        const auto *row = pixels + y * stride;
        auto *dst = yPlane + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) dst[x] = M::luma(row + x * 4);
    }
}

} // namespace versus::video::detail

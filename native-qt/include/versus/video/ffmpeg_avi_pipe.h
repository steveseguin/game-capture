#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace versus::video::detail {

// FFmpeg's nonseekable, video-only AVI output wraps each complete Annex B
// picture in one length-prefixed 00dc chunk. Walk top-level chunks by size.
// A read may contain part of a header, several pictures, or any split between.
// Never search for a marker in compressed data or guess a picture boundary.
enum class AviRead { Pending, Picture, Invalid };

inline AviRead readAviPicture(std::vector<uint8_t> &bytes, bool &inMovie, std::vector<uint8_t> &picture) {
    const auto length = [&](size_t pos) {
        const auto *b = bytes.data() + pos;
        return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
    };
    size_t pos = 0;
    if (!inMovie) {
        if (bytes.size() < 12) return AviRead::Pending;
        if (std::memcmp(bytes.data(), "RIFF", 4) || std::memcmp(bytes.data() + 8, "AVI ", 4))
            return AviRead::Invalid;
        pos = 12;
        constexpr size_t maxHeader = 1024 * 1024;
        for (;;) {
            if (pos > maxHeader) return AviRead::Invalid;
            if (bytes.size() < pos + 12) return AviRead::Pending;
            const auto *tag = bytes.data() + pos;
            if (!std::memcmp(tag, "LIST", 4) && !std::memcmp(tag + 8, "movi", 4)) {
                pos += 12;
                break;
            }
            const auto size = length(pos + 4);
            if (size > maxHeader) return AviRead::Invalid;
            pos += 8 + size + (size & 1);
        }
    }
    if (bytes.size() < pos + 8) return AviRead::Pending;
    const auto size = length(pos + 4);
    if (std::memcmp(bytes.data() + pos, "00dc", 4) || !size || size > 64 * 1024 * 1024)
        return AviRead::Invalid;
    const size_t end = pos + 8 + size;
    const size_t padded = end + (size & 1);
    if (bytes.size() < padded) return AviRead::Pending;
    picture.assign(bytes.begin() + pos + 8, bytes.begin() + end);
    bytes.erase(bytes.begin(), bytes.begin() + padded);
    inMovie = true;
    return AviRead::Picture;
}

} // namespace versus::video::detail

#pragma once

#include "versus/audio/sample_clock.h"
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace versus::output::detail {

// Audio-only Chunkcast has no video clock. Count actual 48 kHz samples
// so waiting for a late callback doesn't shorten every input outage.
class ChunkcastAudioClock {
    using Clock = std::chrono::steady_clock;
    using Samples = std::chrono::duration<int64_t, std::ratio<1, 48000>>;
    Clock::time_point start_{}, lastInput_{}, waitUntil_{};
    int64_t frames_ = 0;
    static constexpr int64_t packetFrames = 960; // 20 ms at 48 kHz

    int64_t deficit(Clock::time_point now, int64_t inputFrames) const {
        const auto elapsed = std::chrono::duration_cast<Samples>(now - start_).count();
        const auto missing = elapsed - frames_ - inputFrames;
        if (!inputFrames) return missing;

        const auto gap = std::chrono::duration_cast<Samples>(now - lastInput_).count() - inputFrames;
        // A single short delay can be jitter. If shorter losses accumulate,
        // leave one packet of headroom and replace the other missing packet.
        if (gap < packetFrames && missing < 2 * packetFrames) return 0;
        // Allow for an incomplete packet from the previous gap.
        return std::min(missing, gap + packetFrames - 1);
    }

  public:
    void reset(Clock::time_point now) {
        start_ = lastInput_ = now;
        waitUntil_ = now + std::chrono::milliseconds(250);
        frames_ = 0;
    }

    bool mayHaveGap(Clock::time_point now, int64_t inputFrames) const {
        return deficit(now, inputFrames) >= packetFrames;
    }

    // Return the number of complete 20 ms Opus frames to fill with silence.
    int advance(Clock::time_point now, int64_t inputFrames, int64_t largestBlock) {
        using namespace std::chrono;
        const auto missing = deficit(now, inputFrames);
        frames_ += inputFrames;
        if (inputFrames > 0) {
            // Check the entire batch before filling a short gap. Delayed
            // callbacks can arrive together and already cover that time.
            lastInput_ = now;
            waitUntil_ = now + std::max(milliseconds(audio::AudioSilenceWaitMs), milliseconds(largestBlock / 48) + 50ms);
        } else if (now < waitUntil_) {
            return 0;
        }
        if (missing < packetFrames) return 0;
        // Limit catch-up after a long suspension to five 400 ms clusters.
        const auto packets = missing / packetFrames;
        frames_ += packets * packetFrames;
        return static_cast<int>(std::min<int64_t>(packets, 100));
    }
};

} // namespace versus::output::detail

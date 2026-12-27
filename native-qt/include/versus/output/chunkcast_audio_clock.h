#pragma once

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

  public:
    void reset(Clock::time_point now) {
        start_ = lastInput_ = now;
        waitUntil_ = now + std::chrono::milliseconds(250);
        frames_ = 0;
    }

    bool mayHaveGap(Clock::time_point now, int64_t inputFrames) const {
        return std::chrono::duration_cast<Samples>(now - lastInput_).count() - inputFrames >= 960;
    }

    // Return the number of complete 20 ms Opus frames to fill with silence.
    int advance(Clock::time_point now, int64_t inputFrames, int64_t largestBlock) {
        using namespace std::chrono;
        const auto elapsed = duration_cast<Samples>(now - start_).count();
        frames_ += inputFrames;
        auto missing = elapsed - frames_;
        if (inputFrames > 0) {
            // Check the entire batch before filling a short gap. Delayed
            // callbacks can arrive together and already cover that time.
            const auto gap = duration_cast<Samples>(now - lastInput_).count() - inputFrames;
            lastInput_ = now;
            waitUntil_ = now + std::max(250ms, milliseconds(largestBlock / 48) + 50ms);
            if (gap < 960) return 0; // Ignore jitter shorter than one Opus frame.
            // Allow for an incomplete 20 ms frame from the previous gap.
            missing = std::min(missing, gap + 959);
        } else if (now < waitUntil_) {
            return 0;
        }
        if (missing < 960) return 0;
        // Limit catch-up after a long suspension to five 400 ms clusters.
        const auto packets = missing / 960;
        frames_ += packets * 960;
        return static_cast<int>(std::min<int64_t>(packets, 100));
    }
};

} // namespace versus::output::detail

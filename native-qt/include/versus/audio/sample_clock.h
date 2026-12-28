#pragma once

#include <cstdint>

namespace versus::audio {

// Allow a delayed device to return a 300 ms batch plus one input block.
// Silence becomes final once an output has published it.
inline constexpr int AudioBurstMs = 320;
inline constexpr int AudioSilenceWaitMs = AudioBurstMs + 30;

// A queue overrun can be shorter than the jitter threshold. Account for
// missing samples once, without advancing past the capture clock or
// mistaking a late callback for more missing audio.
constexpr int64_t advancePastDroppedAudio(int64_t next, int64_t capture, int64_t dropped) {
    if (!next || dropped <= 0 || capture <= next) return next;
    return dropped < capture - next ? next + dropped : capture;
}

// Duration of normalized 48 kHz PCM in 100-ns units. Carry the fractional
// remainder across callbacks so callback size cannot change the clock rate.
class SampleClockFraction {
public:
    constexpr void reset() { remainder_ = 0; }
    constexpr int64_t duration100ns(uint32_t frames) {
        const uint64_t numerator = uint64_t(frames) * 10000000 + remainder_;
        remainder_ = numerator % 48000;
        return static_cast<int64_t>(numerator / 48000);
    }

private:
    uint32_t remainder_ = 0;
};

// Frame offsets for one selected-app monitor at 48 kHz. Pulse's latency
// estimate can lag for seconds after startup or a route change. If it points
// into audio already emitted, use the arrival clock minus *all* unread frames
// so fragments in one batch retain their order and old backlog still expires.
constexpr int64_t monitorBlockStart(int64_t next, int64_t estimate, int64_t firstUnread, int64_t output) {
    if (estimate < output && firstUnread > estimate) estimate = firstUnread;
    // A correction smaller than 50 ms also matters when the old clock would
    // repeatedly trim blocks. Preserve sample cadence through normal jitter.
    if (next < 0 || (next < output && estimate >= output) ||
        estimate - next > 2400 || next - estimate > 2400) return estimate;
    return next;
}

} // namespace versus::audio

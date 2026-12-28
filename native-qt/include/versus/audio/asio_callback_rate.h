#pragma once

#include "versus/audio/sample_clock.h"
#include <cmath>
#include <cstdint>

namespace versus::audio::detail {

// Drain immediately. Keep power-of-two sizes for unsigned counter wrap
// and enough slots for short blocks (including 1 ms at 48 kHz).
inline constexpr unsigned MaxAsioBlocks = 512;
constexpr unsigned asioQueueCapacity(double sampleRate, long frames) {
    unsigned blocks = 8;
    // Limit growth to 32768 frames per channel (32 MiB at 256 inputs).
    while (blocks < MaxAsioBlocks && blocks * frames < sampleRate * AudioBurstMs / 1000 &&
           2 * blocks * frames <= 32768) blocks *= 2;
    return blocks;
}

// A stalled driver can replay past blocks in rapid succession. Only
// backdate them when another callback confirms the burst. A real outage
// followed by normal cadence must retain its original time gap.
class AsioBlockClock {
  public:
    explicit AsioBlockClock(int64_t duration) : duration_(duration) {}

    unsigned expectedBacklog(int64_t arrival) const {
        const auto lag = arrival - previousArrival_ - duration_;
        if (remaining_ || !previousArrival_ || lag <= 500000 || lag > AudioBurstMs * 10000)
            return 0;
        return static_cast<unsigned>((lag + duration_ / 2) / duration_);
    }

    int64_t capture(int64_t arrival, unsigned following = 0) {
        previousArrival_ = arrival;
        if (remaining_) {
            --remaining_;
            capture_ += duration_;
            return capture_;
        }
        remaining_ = following;
        capture_ = arrival - following * duration_;
        return capture_;
    }

  private:
    int64_t duration_;
    int64_t previousArrival_ = 0;
    int64_t capture_ = 0;
    unsigned remaining_ = 0;
};

// Observe the driver clock, not how quickly the worker drains its queue.
// The sequence includes callbacks discarded because the queue was full.
class AsioCallbackRate {
  public:
    enum class Change { None, Mismatch, Recovered };

    AsioCallbackRate(double sampleRate, long frames) : expected_(sampleRate / frames) {}

    Change observe(uint64_t sequence, int64_t time100ns) {
        if (!first_ || sequence <= first_ || time100ns < start_) {
            first_ = sequence;
            start_ = time100ns;
            direction_ = 0;
            return Change::None;
        }
        const auto elapsed = time100ns - start_;
        const auto count = sequence - first_;
        if (elapsed < 20'000'000 || count < 8) return Change::None;

        measured_ = count * 10'000'000.0 / elapsed;
        first_ = sequence;
        start_ = time100ns;
        const double error = measured_ / expected_ - 1.0;
        // Require two consecutive windows in the same direction. A single
        // delayed batch or a pause followed by a burst is not a rate change.
        // Also catch a mismatch between 44.1 and 48 kHz in either direction.
        const int direction = error < -0.06 ? -1 : error > 0.06 ? 1 : 0;
        const bool sustained = direction && direction == direction_;
        direction_ = direction;
        if (!warning_ && sustained) {
            warning_ = true;
            return Change::Mismatch;
        }
        if (warning_ && std::abs(error) < 0.03) {
            warning_ = false;
            return Change::Recovered;
        }
        return Change::None;
    }

    double measured() const { return measured_; }
    double expected() const { return expected_; }

  private:
    double expected_;
    double measured_ = 0;
    uint64_t first_ = 0;
    int64_t start_ = 0;
    int direction_ = 0;
    bool warning_ = false;
};

} // namespace versus::audio::detail

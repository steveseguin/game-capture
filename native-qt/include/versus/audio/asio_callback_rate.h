#pragma once

#include <cmath>
#include <cstdint>

namespace versus::audio::detail {

// Keep space for a short scheduling hiccup even with 1 ms ASIO buffers.
// The worker drains immediately. Powers of two keep indices valid when
// the unsigned producer and consumer counters wrap.
inline constexpr unsigned MaxAsioBlocks = 64;
constexpr unsigned asioQueueCapacity(double sampleRate, long frames) {
    unsigned blocks = 8;
    while (blocks < MaxAsioBlocks && blocks * frames < sampleRate * .032) blocks *= 2;
    return blocks;
}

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

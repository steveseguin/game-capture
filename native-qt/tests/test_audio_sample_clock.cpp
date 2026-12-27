#include "versus/audio/sample_clock.h"
#include "versus/audio/asio_callback_rate.h"
#include <array>
#include <cstdint>
#include <iostream>

using versus::audio::detail::asioQueueCapacity;
static_assert(asioQueueCapacity(48000, 48) == 64);
static_assert(asioQueueCapacity(48000, 64) == 64);
static_assert(asioQueueCapacity(48000, 480) == 16);
static_assert(asioQueueCapacity(48000, 512) == 16);
static_assert(asioQueueCapacity(44100, 2048) == 8);
static_assert(asioQueueCapacity(384000, 1024) == 32);
static_assert(asioQueueCapacity(384000, 32768) == 8);
static_assert(asioQueueCapacity(384000, 1) == 64);
using versus::audio::advancePastDroppedAudio;
static_assert(advancePastDroppedAudio(1000000, 1270000, 250000) == 1250000);
static_assert(advancePastDroppedAudio(1000000, 1240000, 250000) == 1240000);
static_assert(advancePastDroppedAudio(1000000, 1270000, 0) == 1000000);
static_assert(advancePastDroppedAudio(1000000, 990000, 250000) == 1000000);
static_assert(advancePastDroppedAudio(0, 1270000, 250000) == 0);

// Pulse startup corrected by 48 ms (below the normal reset threshold).
using versus::audio::monitorBlockStart;
static_assert(monitorBlockStart(8176, 10480, 10480, 10000) == 10480);
// PipeWire can report 80 ms of latency even for a fresh 10 ms block.
static_assert(monitorBlockStart(8176, 7120, 10480, 10000) == 10480);
// Leaving only 31 live frames from each 480-frame block also breaks stereo.
static_assert(monitorBlockStart(9551, 10480, 10480, 10000) == 10480);
// Keep short jitter, real queued backlog and valid future latency distinct.
static_assert(monitorBlockStart(10480, 10512, 10490, 10000) == 10480);
static_assert(monitorBlockStart(-1, 7120, 8560, 10000) == 8560);
static_assert(monitorBlockStart(-1, 11200, 10480, 10000) == 11200);

// Arithmetic regression gate, not packaged-application testing.
int main() {
    for (const uint32_t block : {128u, 512u, 1024u}) {
        versus::audio::SampleClockFraction clock;
        uint64_t frames = 0;
        int64_t duration = 0;
        while (frames < 48000ULL * 7200) {
            frames += block;
            duration += clock.duration100ns(block);
            // Compare against the total frame count, independent of partitioning.
            if (duration != static_cast<int64_t>(frames * 10000000 / 48000)) return 1;
        }
        clock.reset();
        if (clock.duration100ns(240) != 50000) return 2;
    }
    versus::audio::SampleClockFraction mixed;
    uint64_t frames = 0;
    int64_t duration = 0;
    for (unsigned index = 0; index < 100000; ++index) {
        const auto block = std::array<uint32_t, 7>{1, 128, 511, 512, 1024, 4096, 16384}[index % 7];
        frames += block;
        duration += mixed.duration100ns(block);
        if (duration != static_cast<int64_t>(frames * 10000000 / 48000)) return 3;
        if (index % 137 == 0) {
            mixed.reset(); frames = 0; duration = 0;
        }
    }
    std::cout << "Sample-clock arithmetic gate passed\n";
}

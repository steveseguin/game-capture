#pragma once

#include <algorithm>
#include <cstdint>

namespace versus::platform {

// ScreenCaptureKit and AVFoundation already timestamp images on the audio
// capture clock. The output pacer can run a frame or more behind that clock.
// Track this delay without passing capture jitter or duplicate PTS to RTP.
class MacVideoClock {
  public:
    int64_t captureDelay100ns(int64_t slot, int64_t capture) {
        const bool firstSlot = lastSlot_ == 0;
        const int64_t elapsed = slot - lastSlot_;
        lastSlot_ = slot;
        // A held picture must keep advancing at the output rate. Ignore
        // discontinuities and stale samples after a suspension or stall.
        if (capture <= 0 || capture == lastCapture_ || capture > slot ||
            slot - capture > 1000000) return delay_;
        lastCapture_ = capture;
        const int64_t measured = slot - capture;
        if (firstSlot || elapsed > 10000000) {
            delay_ = measured;
        } else if (elapsed > 0) {
            // Smooth over several fresh pictures. Bound each change to 1/32
            // of a slot so even a sudden queue change preserves cadence.
            const int64_t step = elapsed / 32;
            delay_ += std::clamp((measured - delay_) / 8, -step, step);
        }
        return delay_;
    }

  private:
    int64_t lastSlot_ = 0, lastCapture_ = 0, delay_ = 0;
};

} // namespace versus::platform

#pragma once

#include "versus/webrtc/media_clock.h"
#include "versus/webrtc/webrtc_client.h"
#include <algorithm>
#include <mutex>

namespace versus::webrtc {

// Observe authenticated RTCP receiver reports, without changing media clocks.
// Learn that a receiver reports regularly before using silence as a failure
// signal. Receivers without reports retain ordinary ICE failure detection.
class ReceiverFeedback {
  public:
    void received(const uint8_t *videoBlock = nullptr, uint32_t arrival = 0) {
        const auto now = mediaTime100ns() / 10000;
        std::lock_guard lock(mutex_);
        if (lastMs_) longestGapMs_ = std::max(longestGapMs_, now - lastMs_);
        else firstMs_ = now;
        lastMs_ = now;
        ++reports_;
        if (videoBlock) {
            videoReportMs_ = now;
            lossPercent_ = videoBlock[4] * (100.0 / 256);
            // RFC 3550 section 6.4.1. Compact NTP wraps every 65536 seconds.
            const auto read32 = [](const uint8_t *p) {
                return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
            };
            const uint32_t lastSr = read32(videoBlock + 16);
            const uint32_t elapsed = arrival - lastSr - read32(videoBlock + 20);
            rttMs_ = lastSr && elapsed < 10u * 65536 ? elapsed * (1000.0 / 65536) : -1;
        }
    }
    VideoTransportStats videoStats() const {
        std::lock_guard lock(mutex_);
        VideoTransportStats result;
        result.retransmissions = retransmissions_;
        if (videoReportMs_ && mediaTime100ns() / 10000 - videoReportMs_ < 10000) {
            result.rttMs = rttMs_;
            result.lossPercent = lossPercent_;
        }
        return result;
    }
    void videoRetransmitted() {
        std::lock_guard lock(mutex_);
        ++retransmissions_;
    }
    ReceiverFeedbackStatus status() const {
        std::lock_guard lock(mutex_);
        ReceiverFeedbackStatus result;
        result.reports = reports_;
        if (lastMs_) result.ageMs = std::max<int64_t>(0, mediaTime100ns() / 10000 - lastMs_);
        if (reports_ >= 3 && lastMs_ - firstMs_ >= 10000)
            result.timeoutMs = std::clamp<int64_t>(longestGapMs_ * 3 + 1000, 15000, 60000);
        return result;
    }
  private:
    mutable std::mutex mutex_;
    int64_t firstMs_ = 0, lastMs_ = 0, longestGapMs_ = 0;
    uint64_t reports_ = 0;
    uint64_t retransmissions_ = 0;
    int64_t videoReportMs_ = 0;
    double rttMs_ = -1, lossPercent_ = -1;
};
} // namespace versus::webrtc

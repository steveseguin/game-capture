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
        auto result = sample_;
        result.retransmissions = retransmissions_;
        result.repairsLimited = limited_;
        result.fecPackets = fecPackets_;
        const int64_t now = mediaTime100ns() / 10000;
        if (now < fecPausedUntilMs_) result.fecActive = false;
        result.repairSurge = surgeUntilMs_ > now;
        if (now - windowMs_ > 2000) {
            result.sampled = result.congested = result.fecActive = false;
            result.videoKbps = 0;
            result.repairPercent = 0;
        }
        if (videoReportMs_ && now - videoReportMs_ < 10000) {
            result.rttMs = rttMs_;
            result.lossPercent = lossPercent_;
        }
        return result;
    }
    // Count packetized video before pacing. Keep the repair allowance per
    // viewer and earn it with fresh media, so a stalled link cannot accumulate it.
    void videoSent(size_t bytes, size_t packets) {
        const auto now = mediaTime100ns() / 10000;
        std::lock_guard lock(mutex_);
        // A single reordered burst should not force a quality switch. Require
        // heavy repair demand in two adjacent short windows. The one-second
        // counters below keep their original cadence for diagnostics and FEC.
        if (!shortStartMs_ || now - shortStartMs_ > 500) {
            shortStartMs_ = now;
            shortPackets_ = shortRequests_ = 0;
            previousHeavy_ = false;
        }
        shortPackets_ += packets;
        if (now - shortStartMs_ >= 125) {
            const bool heavy = shortRequests_ >= 5 && shortRequests_ * 100 >= shortPackets_ * 15;
            if (heavy && previousHeavy_) {
                surgeUntilMs_ = now + 350;
                // Do not add parity to a sustained burst while the slower
                // receiver-report window still indicates light loss.
                fecPausedUntilMs_ = now + 5000;
            }
            previousHeavy_ = heavy;
            shortStartMs_ = now;
            shortPackets_ = shortRequests_ = 0;
        }
        // Only Protect audio enforces this budget. Avoid sending a backlog
        // of repairs into a saturated link while the encoder responds.
        repairBudget_ = now < surgeUntilMs_
            ? std::min<size_t>(3000, repairBudget_ + bytes / 32)
            : std::min<size_t>(24000, repairBudget_ + bytes / 8);
        if (!windowMs_ || now - windowMs_ > 2500) {
            windowMs_ = now;
            bytes_ = packets_ = requests_ = 0;
            sample_ = {};
        }
        bytes_ += bytes;
        packets_ += packets;
        const auto elapsed = now - windowMs_;
        if (elapsed < 1000) return;
        sample_.sampleMs = now;
        sample_.videoKbps = int(bytes_ * 8 / elapsed);
        sample_.repairPercent = 100.0 * requests_ / std::max<size_t>(1, packets_);
        const bool fresh = videoReportMs_ && now - videoReportMs_ < 3000;
        const auto loss = fresh ? lossPercent_ : 0.0;
        const auto pressure = std::max(loss, sample_.repairPercent);
        sample_.sampled = fresh || requests_ >= 3;
        const bool rising = fresh && previousRtt_ >= 0 && rttMs_ > previousRtt_ + 40;
        previousRtt_ = fresh ? rttMs_ : -1;
        sample_.congested = sample_.sampled && (pressure >= 4 || (pressure >= 1 && rising));
        sample_.fecActive = fresh && !sample_.congested && !rising && pressure >= 0.25;
        bytes_ = packets_ = requests_ = 0;
        windowMs_ = now;
    }
    bool allowRepair(size_t bytes, bool limit) {
        std::lock_guard lock(mutex_);
        ++requests_;
        ++shortRequests_;
        // Protect isolated drops only. Several losses in one short window
        // can exceed the single-XOR repair capacity and compete with retries.
        if (sample_.fecActive && shortRequests_ >= 5 && shortRequests_ * 100 >= shortPackets_ * 4)
            fecPausedUntilMs_ = mediaTime100ns() / 10000 + 5000;
        if (limit && bytes > repairBudget_) {
            ++limited_;
            return false;
        }
        if (limit) repairBudget_ -= bytes;
        ++retransmissions_;
        return true;
    }
    // Parity shares the media sequence space. When the receiver asks for
    // missing parity, stop introducing new parity gaps for this viewer.
    // Continue normal retransmission, including the requested parity.
    void parityRequested() {
        std::lock_guard lock(mutex_);
        fecPausedUntilMs_ = mediaTime100ns() / 10000 + 5000;
    }
    void protectedPackets(size_t count) {
        std::lock_guard lock(mutex_);
        fecPackets_ += count;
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
    uint64_t retransmissions_ = 0, limited_ = 0, fecPackets_ = 0;
    size_t repairBudget_ = 12000, bytes_ = 0, packets_ = 0, requests_ = 0;
    int64_t windowMs_ = 0, shortStartMs_ = 0, surgeUntilMs_ = 0;
    size_t shortPackets_ = 0, shortRequests_ = 0;
    bool previousHeavy_ = false;
    VideoTransportStats sample_;
    double previousRtt_ = -1;
    int64_t videoReportMs_ = 0, fecPausedUntilMs_ = 0;
    double rttMs_ = -1, lossPercent_ = -1;
};
} // namespace versus::webrtc

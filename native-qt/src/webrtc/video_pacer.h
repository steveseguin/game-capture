#pragma once

#include "versus/media_defaults.h"
#include "versus/webrtc/webrtc_client.h"
#include <rtc/mediahandler.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace versus::webrtc {
// Spread encoded-frame bursts without holding up audio, RTCP or retransmits.
// A stalled destination fails instead of growing memory or streaming old video.
class VideoPacer final : public rtc::MediaHandler {
    using Clock = std::chrono::steady_clock;
    struct Pending {
        rtc::message_ptr packet;
        rtc::message_callback send;
        Clock::time_point due, queued;
    };
    static constexpr size_t maxBytes = 8 * 1024 * 1024;
    static constexpr size_t immediatePackets = 3;
  public:
    // VDO.Ninja smooths individual frames. WHIP keeps its continuous rate limit.
    VideoPacer() : bytesPerSecond_(0), thread_([this] { run(); }) {}
    explicit VideoPacer(int bitrateKbps) : bytesPerSecond_(std::max(128, bitrateKbps)*125.0*1.25), thread_([this] { run(); }) {}
    ~VideoPacer() { stop(); }
    void stop() {
        { std::lock_guard lock(mutex_); stopped_ = true; queue_.clear(); bytes_ = 0; }
        ready_.notify_all(); if (thread_.joinable()) thread_.join();
    }
    bool failed() const { return failed_.load(); }
    bool smoothsFrames() const { return bytesPerSecond_ == 0; }
    bool takeFrameFailure() { return smoothsFrames() && failed_.exchange(false); }

    // The caller serializes beginFrame and track writes across both video tracks.
    // VP9 supplies one RTP packet per call. Other packetizers supply a full frame.
    bool beginFrame(const EncodedVideoPacket &frame, size_t fragmentBytes, bool alpha = false) {
        std::lock_guard lock(mutex_);
        const auto now = Clock::now();
        const auto bytes = frame.data.size();
        const auto fragments = fragmentBytes ? (bytes + fragmentBytes - 1) / fragmentBytes : 0;
        // Manual VP9 adds a 12-byte RTP header and one descriptor per fragment.
        if (takeFrameFailure()) return false;
        if (stopped_ || bytes > maxBytes - bytes_ ||
            fragments > (maxBytes - bytes_ - bytes) / 13 ||
            (!queue_.empty() && now - queue_.front().queued > std::chrono::milliseconds(50))) {
            ++stats_.failures;
            return false;
        }
        stats_.largestFrameBytes = std::max<uint64_t>(stats_.largestFrameBytes, bytes);
        // Stagger copies of large frames across viewers by up to 1.5 ms.
        const bool large = bytes > immediatePackets * defaults::RtpVideoFragmentBytes;
        const auto offset = std::chrono::microseconds(large ? (frame.pacingSlot % 4) * 500 : 0);
        frameStart_ = std::max(now + offset, next_);
        // Allow 4x the current tier's rate and bound the scheduled backlog.
        // Leave room for the primary frame after its mask on the shared FIFO.
        const auto span = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(bytes / (std::max(128, frame.pacingBitrateKbps) * 125.0 * 4)));
        const auto deadline = now + std::chrono::milliseconds(alpha ? 3 : 8);
        frameEnd_ = std::max(frameStart_, std::min(deadline, frameStart_ + span));
        framePackets_ = fragments;
        packetIndex_ = 0;
        return true;
    }

    VideoPacingStats stats() {
        std::lock_guard lock(mutex_);
        auto result = stats_;
        result.queuedBytes = bytes_;
        if (result.packets) result.meanDelayMs = totalDelayMs_ / result.packets;
        return result;
    }

    void outgoing(rtc::message_vector &messages, const rtc::message_callback &send) override {
        std::lock_guard lock(mutex_); const auto now = Clock::now();
        if (smoothsFrames() && !framePackets_) {
            // Check the entire packetized frame before admitting any of it.
            auto available = maxBytes - bytes_;
            for (const auto &packet : messages) {
                if (packet->size() > available) {
                    failed_ = true;
                    ++stats_.failures;
                    messages.clear();
                    return;
                }
                available -= packet->size();
            }
            framePackets_ = messages.size();
        }
        for (const auto &packet : messages) {
            if (stopped_ || failed_) break;
            if (!smoothsFrames()) {
                if (bytes_ + packet->size() > maxBytes || next_-now > std::chrono::milliseconds(750)) {
                    failed_ = true; queue_.clear(); bytes_ = 0; break;
                }
                next_ = std::max(next_, now);
                queue_.push_back({packet, send, next_, now});
                next_ += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(packet->size()/bytesPerSecond_));
            } else {
                next_ = frameStart_;
                if (++packetIndex_ > immediatePackets && framePackets_ > immediatePackets) {
                    next_ += (frameEnd_ - frameStart_) * (packetIndex_ - immediatePackets) /
                             (framePackets_ - immediatePackets);
                }
                queue_.push_back({packet, send, next_, now});
            }
            bytes_ += packet->size();
        }
        messages.clear(); ready_.notify_one();
    }
  private:
    void run() {
        std::unique_lock lock(mutex_);
        while (!stopped_) {
            if (queue_.empty()) { ready_.wait(lock, [&] { return stopped_ || !queue_.empty(); }); continue; }
            const auto due = queue_.front().due;
            if (Clock::now() < due) { ready_.wait_until(lock, due); continue; }
            auto item = std::move(queue_.front()); queue_.pop_front(); bytes_ -= item.packet->size();
            if (smoothsFrames()) {
                const double delayMs = std::chrono::duration<double, std::milli>(Clock::now() - item.queued).count();
                totalDelayMs_ += delayMs;
                stats_.maxDelayMs = std::max(stats_.maxDelayMs, delayMs);
                ++stats_.packets;
                if (item.due > item.queued) ++stats_.delayedPackets;
            }
            lock.unlock();
            bool sendFailed = false;
            try { item.send(item.packet); } catch (...) { sendFailed = true; }
            lock.lock();
            if (sendFailed) {
                failed_ = true;
                ++stats_.failures;
                queue_.clear();
                bytes_ = 0;
            }
        }
    }
    const double bytesPerSecond_;
    std::atomic<bool> failed_{false}; bool stopped_ = false; size_t bytes_ = 0;
    std::mutex mutex_; std::condition_variable ready_; std::deque<Pending> queue_;
    Clock::time_point next_{}, frameStart_{}, frameEnd_{};
    size_t framePackets_ = 0, packetIndex_ = 0;
    VideoPacingStats stats_;
    double totalDelayMs_ = 0;
    std::thread thread_;
};
} // namespace versus::webrtc

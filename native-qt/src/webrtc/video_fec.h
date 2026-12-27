#pragma once

#include "receiver_feedback.h"
#include <rtc/mediahandler.hpp>
#include <rtc/rtppacketizationconfig.hpp>
#include <cstring>
#include <sstream>
#include <unordered_set>

namespace versus::webrtc {

// RFC 5109 level zero protection inside single-block RED (RFC 2198).
// Only the primary H.264 packetizer uses this path. Protect groups within
// one frame, without buffering a packet across frames or delaying audio.
class VideoFec final : public rtc::MediaHandler {
  public:
    VideoFec(std::shared_ptr<rtc::RtpPacketizationConfig> config,
             std::shared_ptr<ReceiverFeedback> feedback, std::function<bool()> enabled)
        : config_(std::move(config)), feedback_(std::move(feedback)), enabled_(std::move(enabled)) {}

    static bool isParity(const rtc::message_ptr &packet) {
        // Only this packetizer emits fixed-header RED with a single ULPFEC block.
        return packet->size() >= 27 && (*packet)[0] == rtc::byte{0x80} &&
               (*packet)[1] == rtc::byte{116} && (*packet)[12] == rtc::byte{117};
    }

    static bool accepted(const std::string &sdp) {
        std::istringstream input(sdp);
        std::string line;
        bool video = false, red = false, fec = false, h264 = false;
        std::unordered_set<int> formats;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("m=", 0) == 0) {
                if (video) break;
                video = line.rfind("m=video ", 0) == 0;
                if (!video) continue;
                std::istringstream media(line);
                std::string kind, port, proto;
                media >> kind >> port >> proto;
                if (port == "0") return false;
                int pt;
                while (media >> pt) formats.insert(pt);
            } else if (video) {
                if (line == "a=inactive" || line == "a=sendonly") return false;
                h264 |= line == "a=rtpmap:96 H264/90000";
                red |= line == "a=rtpmap:116 red/90000";
                fec |= line == "a=rtpmap:117 ulpfec/90000";
            }
        }
        return h264 && red && fec && formats.count(96) && formats.count(116) && formats.count(117);
    }

    void outgoing(rtc::message_vector &messages, const rtc::message_callback &) override {
        const size_t count = messages.size();
        if (count < 10 || !enabled_() || !feedback_->videoStats().fecActive) return;
        for (const auto &message : messages) {
            if (message->size() <= 12 || message->size() > 1400 ||
                (*message)[0] != rtc::byte{0x80} || (int((*message)[1]) & 127) != 96) return;
        }
        // Fixed 12-byte headers, no CSRC, extension or padding. XOR the
        // original RTP packets before wrapping them in RED for transmission.
        size_t added = 0;
        for (size_t start = 0, end; start + 10 <= count; start = end) {
            // Keep the parity packet budget. Fold a final 1-9 fragments into
            // the preceding group using RFC 5109's 48-bit mask (four more bytes).
            end = count - start < 26 ? count : start + 16;
            const bool longMask = end - start > 16;
            const size_t headerBytes = longMask ? 18 : 14;
            size_t longest = 0, total = 0;
            for (size_t i = start; i < end; ++i) {
                longest = std::max(longest, messages[i]->size() - 12);
                total += messages[i]->size();
            }
            if (longest * 9 > total) continue;
            auto parity = rtc::make_message(13 + headerBytes + longest);
            auto *header = reinterpret_cast<uint8_t *>(parity->data());
            std::memcpy(header, messages[start]->data(), 12);
            header[1] = 116;
            header[12] = 117;
            auto *fec = header + 13;
            std::memset(fec, 0, headerBytes + longest);
            if (longMask) fec[0] = 0x40; // L bit
            fec[2] = header[2];
            fec[3] = header[3];
            const uint16_t seq = config_->sequenceNumber++;
            header[2] = uint8_t(seq >> 8);
            header[3] = uint8_t(seq);
            fec[10] = uint8_t(longest >> 8);
            fec[11] = uint8_t(longest);
            for (size_t i = start; i < end; ++i) {
                const auto *data = reinterpret_cast<const uint8_t *>(messages[i]->data());
                const size_t length = messages[i]->size() - 12;
                fec[1] ^= data[1];
                for (int j = 4; j < 8; ++j) fec[j] ^= data[j];
                fec[8] ^= uint8_t(length >> 8);
                fec[9] ^= uint8_t(length);
                fec[12 + (i - start) / 8] |= uint8_t(0x80 >> ((i - start) % 8));
                for (size_t j = 0; j < length; ++j) fec[headerBytes + j] ^= data[12 + j];
            }
            messages.push_back(std::move(parity));
            ++added;
        }
        if (!added) return;
        for (size_t i = 0; i < count; ++i) {
            auto &packet = *messages[i];
            packet[1] = rtc::byte((int(packet[1]) & 128) | 116);
            packet.insert(packet.begin() + 12, rtc::byte{96});
        }
        feedback_->protectedPackets(added);
    }

  private:
    std::shared_ptr<rtc::RtpPacketizationConfig> config_;
    std::shared_ptr<ReceiverFeedback> feedback_;
    std::function<bool()> enabled_;
};
} // namespace versus::webrtc

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <rtc/common.hpp>

#include "versus/webrtc/ice_config.h"

namespace versus::webrtc {

struct EncodedVideoPacket {
    std::vector<uint8_t> data;
    int64_t pts = 0;
    bool isKeyframe = false;
    int pacingBitrateKbps = 0;
    unsigned pacingSlot = 0;
};

// Local send admission/failure diagnostics, not a signaling protocol field.
// A closed or retired track is still a failed send for the existing bool API.
enum class VideoSendFailure {
    None,
    TransportUnavailable,
    EmptyPacket,
    TrackUnavailable,
    PacketizerUnavailable,
    PacerFailed,
    SendFailed,
    TrackClosedDuringSend,
    Count
};

const char *videoSendFailureName(VideoSendFailure reason);

struct EncodedAudioPacket {
    std::vector<uint8_t> data;
    int64_t pts = 0;
    uint32_t sampleRate = 48000;
    uint16_t channels = 2;
    bool pcm = false;
};

struct PeerConfig {
    std::vector<IceServerConfig> iceServers;
    IceMode iceMode = IceMode::All;
    // WHIP may need an offer to discover TURN credentials in the POST response.
    // The transport still enforces Relay policy; no direct pair is permitted.
    bool allowRelayDiscovery = false;
    TurnRegistryProvenance turnRegistry;
    enum class VideoCodec {
        H264,
        H265,
        AV1,
        VP9
    };
    VideoCodec videoCodec = VideoCodec::H264;
    bool enableAlphaTrack = false;
    bool enableDataChannel = true;
    bool initialVideo = false;
    bool initialAudio = false;
    int audioChannels = 2;
    bool pcmAudio = false;
    bool audioRed = false;
    // Native WHIP only; VDO.Ninja retains its existing transport policy.
    int videoBitrateKbps = 0;
    int recoveryHistoryMs = 1500;
    int playoutDelayMs = 500;
    bool initialAlpha = false;
    // Keep an inactive alpha m-line before data until the receiver opts in.
    bool reserveAlphaTrack = false;
    bool packedAlpha = false;
    int videoWidth = 1920;
    int videoHeight = 1080;
    int videoFps = 60;
    bool protectAudio = false, videoFec = false;
    bool videoPacing = false;
};

struct VideoPacingStats {
    uint64_t packets = 0, delayedPackets = 0, failures = 0;
    uint64_t queuedBytes = 0, largestFrameBytes = 0;
    double meanDelayMs = 0, maxDelayMs = 0;
};

struct VideoTransportStats {
    VideoPacingStats pacing;
    double rttMs = -1, lossPercent = -1;
    uint64_t retransmissions = 0, repairsLimited = 0, fecPackets = 0;
    int videoKbps = 0;
    int64_t sampleMs = 0;
    bool repairSurge = false;
    double repairPercent = 0;
    bool congested = false, sampled = false, fecNegotiated = false, fecActive = false;
};

enum class ConnectionState {
    Disconnected,
    Connecting,
    Connected,
    Failed,
    Closed
};

enum class SelectedIcePath {
    Unknown,
    Host,
    Stun,
    TurnRelay
};

const char *selectedIcePathName(SelectedIcePath path);

struct ReceiverFeedbackStatus {
    int64_t ageMs = -1;
    int64_t timeoutMs = 0;
    uint64_t reports = 0;
    int videoPlayoutMs = 0;
    bool videoNack = false, videoPli = false, videoRtx = false, audioRed = false;
    uint64_t retransmitted = 0, repairMisses = 0;
};

struct MediaPlanChange {
    bool changed = false;
    bool videoAdded = false;
    bool alphaAdded = false;
    bool alphaDirectionChanged = false;
    bool audioAdded = false;
};

class WebRtcClientTestAccess;

class WebRtcClient {
  public:
    using IceCandidateCallback = std::function<void(const std::string &candidate,
                                                    const std::string &mid,
                                                    int mlineIndex,
                                                    uint64_t transportGeneration)>;
    using StateCallback = std::function<void(ConnectionState, uint64_t transportGeneration)>;
    using KeyframeRequestCallback = std::function<void(uint64_t transportGeneration)>;
    using DataMessageCallback = std::function<void(const std::string &message,
                                                   uint64_t transportGeneration)>;
    using DataChannelStateCallback = std::function<void(bool open, uint64_t transportGeneration)>;

    WebRtcClient();
    ~WebRtcClient();
    WebRtcClient(const WebRtcClient &) = delete;
    WebRtcClient &operator=(const WebRtcClient &) = delete;
    WebRtcClient(WebRtcClient &&) = delete;
    WebRtcClient &operator=(WebRtcClient &&) = delete;

    bool initialize(const PeerConfig &config);
    void shutdown();
    bool resetPeerConnection(bool initialVideo = false, bool initialAudio = false, bool initialAlpha = false);
    void setVideoCodec(PeerConfig::VideoCodec codec, bool enableAlphaTrack = false);

    bool setRemoteDescription(const std::string &sdp, const std::string &type);
    std::string createOffer();
    // WHIP can post a complete offer after gathering, without trickle PATCHes.
    bool iceGatheringComplete() const;
    std::string localDescriptionWithCandidates() const;
    std::string createAnswer(const std::string &offer);
    bool addRemoteCandidate(const std::string &candidate, const std::string &mid, int mlineIndex);

    void prepareForShutdown();
    void setIceCandidateCallback(IceCandidateCallback cb);
    void setStateCallback(StateCallback cb);
    void setKeyframeRequestCallback(KeyframeRequestCallback cb);
    void setDataMessageCallback(DataMessageCallback cb);
    void setDataChannelStateCallback(DataChannelStateCallback cb);
    MediaPlanChange ensureMediaTracks(bool enableVideo, bool enableAudio, bool enableAlpha);

    bool sendVideo(const EncodedVideoPacket &packet, VideoSendFailure *failure = nullptr);
    bool sendAlphaVideo(const EncodedVideoPacket &packet);
    bool sendAudio(const EncodedAudioPacket &packet, size_t *payloadBytesSent = nullptr);
    bool sendDataMessage(const std::string &message);
    bool isDataChannelOpen() const;
    ConnectionState connectionState() const;
    uint64_t transportGeneration() const;
    bool hasActiveVideoTrack() const;
    std::string videoMid() const;
    bool hasActiveAlphaVideoTrack() const;
    bool hasActiveAudioTrack() const;
    bool hasConfiguredVideoTrack() const;
    bool hasConfiguredAudioTrack() const;
    SelectedIcePath selectedIcePath() const;
    ReceiverFeedbackStatus receiverFeedback() const;
    VideoTransportStats videoTransportStats() const;

  private:
    friend class WebRtcClientTestAccess;
    void configureAudioFromDescription(const std::string &sdp);

    void setConcurrencyTestHooks(std::function<void(uint64_t)> beforeVideoSend,
                                 std::function<void(uint64_t)> beforeCallbackAdmission,
                                 std::function<void(uint64_t)> afterTransportClose,
                                 std::function<void(uint64_t)> beforeStateCommit);
    void invokeDataMessageCallbackForTesting(const std::string &message,
                                             uint64_t transportGeneration);
    void invokeIceCandidateCallbackForTesting(
        const std::string &candidate,
        const std::string &mid,
        int mlineIndex,
        uint64_t transportGeneration);
    void invokeStateCallbackForTesting(ConnectionState state,
                                       uint64_t transportGeneration);
    void invokeDataChannelStateCallbackForTesting(bool open,
                                                  uint64_t transportGeneration);
    std::size_t callbacksInFlightForTesting() const;
    std::pair<uint16_t, uint16_t> vp9SequenceNumbersForTesting() const;

    struct Impl;
    // libdatachannel callbacks can finish after a transport has been retired.
    // Keeping Impl shared lets callbacks hold only a weak reference instead of
    // dereferencing a destroyed WebRtcClient.
    std::shared_ptr<Impl> impl_;
};

}  // namespace versus::webrtc

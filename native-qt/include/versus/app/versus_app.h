#pragma once

#include "versus/audio/sample_clock.h"
#include "versus/platform/atomic_shared_ptr.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <future>
#include <functional>
#include <limits>
#include <mutex>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "versus/signaling/vdo_signaling.h"
#include "versus/app/alpha_frame_pairer.h"
#include "versus/app/dual_stream_policy.h"
#include "versus/app/peer_operation_executor.h"
#include "versus/webrtc/webrtc_client.h"
#include "versus/video/camera_capture.h"
#include "versus/video/spout_capture.h"
#ifdef __APPLE__
#include "versus/platform/macos_syphon_capture.h"
#endif
#include "versus/video/video_encoder.h"
#include "versus/video/window_capture.h"
#include "versus/audio/opus_encoder.h"
#include "versus/audio/pcm_encoder.h"
#include "versus/audio/window_audio_capture_core.h"
#include "versus/audio/audio_format_converter.h"
#include "versus/output/output_session.h"

namespace versus::app {

enum class AudioSourceMode {
    SelectedWindow,
    DefaultOutput,
    CommunicationsOutput,
    DefaultMicrophone,
    None
};

enum class VideoSourceMode {
    Window,
    Spout,
#ifdef __APPLE__
    Syphon,
#endif
    Camera
};

struct StreamMetrics {
    double videoBitrateKbps = 0.0;
    double audioBitrateKbps = 0.0;
    double frameRate = 0.0;
    double captureRate = 0.0;
    double droppedFrameRate = 0.0;
    int width = 0;
    int height = 0;
    std::string codec;
    std::string encoder;
    int peerCount = 0;
    int hqPeerCount = 0;
    int lqPeerCount = 0;
    int activeVideoPeers = 0;
    int activeAudioPeers = 0;
    int packedAlphaWaitingPeers = 0;
    uint64_t videoFramesCaptured = 0;
    uint64_t videoFramesSent = 0;
    uint64_t videoFramesDropped = 0;
    uint64_t audioPacketsSent = 0;
    uint64_t audioBytesSent = 0;
    uint64_t videoEncodeFailures = 0;
    uint64_t videoEncodeTimeouts = 0;
    uint64_t videoEncodeHardFailures = 0;
    uint64_t videoSendFailures = 0;
    uint64_t alphaPacketsSent = 0;
    uint64_t alphaEncodeFailures = 0;
    uint64_t alphaEncodeTimeouts = 0;
    uint64_t alphaFramesQueued = 0;
    uint64_t alphaFramesDropped = 0;
    uint64_t alphaSendFailures = 0;
    uint64_t audioSendFailures = 0;
};

struct ConnectionHealth {
    double videoRttMs = -1, videoLossPercent = -1, pacingDelayMs = -1;
    uint64_t videoRetransmissions = 0;
    std::string iceMode;
    std::string candidatePath;
    int resolvedIceServers = 0;
    int peerCount = 0;
    int hqPeerCount = 0;
    int lqPeerCount = 0;
    int activeVideoPeers = 0;
    int activeAudioPeers = 0;
    int packedAlphaWaitingPeers = 0;
    std::string codec;
    std::string encoder;
    std::string requestedEncoder;
    std::string encoderCategory;
    std::string encoderFallbackReason;
    double videoBitrateKbps = 0.0;
    double audioBitrateKbps = 0.0;
    double frameRate = 0.0;
    double droppedFrameRate = 0.0;
    int width = 0;
    int height = 0;
    uint64_t videoFramesCaptured = 0;
    uint64_t videoFramesSent = 0;
    uint64_t videoFramesDropped = 0;
    uint64_t videoEncodeFailures = 0;
    uint64_t videoEncodeTimeouts = 0;
    uint64_t videoEncodeHardFailures = 0;
    uint64_t videoSendFailures = 0;
    uint64_t alphaPacketsSent = 0;
    uint64_t alphaEncodeFailures = 0;
    uint64_t alphaEncodeTimeouts = 0;
    uint64_t alphaFramesQueued = 0;
    uint64_t alphaFramesDropped = 0;
    uint64_t alphaSendFailures = 0;
    uint64_t audioSendFailures = 0;
    double systemCpuPercent = -1.0;
    double systemMemoryPercent = -1.0;
    uint64_t systemMemoryUsedBytes = 0;
    uint64_t systemMemoryTotalBytes = 0;
    std::string lastPeerDisconnectReason;
};

struct SourceHealth {
    VideoSourceMode mode = VideoSourceMode::Window;
    std::string sourceId;
    bool hasFrame = false;
#ifdef __APPLE__
    bool suspended = false;
#endif
    bool bgra = false;
    int width = 0;
    int height = 0;
    uint64_t sampledFrames = 0;
    uint64_t resizeCount = 0;
    double transparentRatio = 0.0;
    double translucentRatio = 0.0;
    double opaqueRatio = 0.0;
    double greenRatio = 0.0;
    double colorContentRatio = 0.0;
    bool alphaDetected = false;
    bool greenBackgroundLikely = false;
    bool largeSource = false;
};

struct StartOptions {
    output::Config output;
    std::string room;
    std::string password;
    std::string label;
    std::string streamId;
    std::string server = "wss://wss.vdo.ninja:443";
    std::string salt = "vdo.ninja";
    int maxViewers = 10;
    bool roomModeLqEnabled = true;
    bool remoteControlEnabled = false;
    std::string remoteControlToken;
    webrtc::IceMode iceMode = webrtc::IceMode::All;
    bool freshFrames = false, protectAudio = false, adaptiveBitrate = false, videoFec = false;
    bool viewerFallback = false;
    bool allowLiveTuning = false;
    bool testStream = false;
    bool videoPacing = false;
    std::string groups;
};

class VersusApp {
  public:
    using RuntimeEventCallback = std::function<void(const std::string &, bool fatal)>;

    explicit VersusApp(std::size_t peerOperationMaxQueued = 1024);
    ~VersusApp();

    bool initialize();
    void shutdown();

    std::vector<versus::video::WindowInfo> listWindows();
    std::vector<versus::video::WindowInfo> listSpoutSenders();
#ifdef __APPLE__
    std::vector<versus::video::WindowInfo> listSyphonServers();
    void setSyphonPremultiplied(bool enabled) { syphonPremultiplied_.store(enabled); }
#endif
    std::vector<versus::video::WindowInfo> listCameras();
    std::vector<versus::audio::AudioDeviceInfo> listAudioInputDevices();
    std::string lastCaptureError() const;
    bool startCapture(const std::string &windowId);
#ifdef _WIN32
    bool startCapture(VideoSourceMode mode, const std::string &sourceId, bool audioOnly = false,
                      const video::GameSelection &game = {});
#else
    bool startCapture(VideoSourceMode mode, const std::string &sourceId, bool audioOnly = false);
#endif
    void stopCapture();
#ifdef __linux__
    void setDesktopCaptureOptions(const video::DesktopCaptureOptions &options) { windowCapture_.setDesktopOptions(options); }
    bool startWindowPreview(const std::string &sourceId = "portal:window");
    void requestAudioReconnect() {
        if (live_.load() && !audioReconnectInProgress_.exchange(true)) audioReconnectRequested_.store(true);
    }
    bool audioReconnecting() const { return audioReconnectInProgress_.load(); }
    bool hasWindowPreview() const { return windowPreview_.load(); }
    bool isWindowPreviewActive() const;
    void prepareCaptureStart();
    void cancelCaptureStart();
    bool captureStartCancelled() const;
#endif
    void setSelectedWindow(const std::string &windowId);
    void setVideoSourceMode(VideoSourceMode mode);

    bool goLive(const StartOptions &options);
    void stopLive();

    void setVideoConfig(const versus::video::EncoderConfig &config);
    void setAudioSourceMode(AudioSourceMode mode);
#if defined(__linux__) || defined(_WIN32)
    std::string audioCaptureWarning() const;
#endif
#ifdef __linux__
    void setAudioProcess(uint32_t processId, uint64_t processStartTime = 0);
    void setCommunicationsOutputDeviceId(const std::string &deviceId);
    bool microphoneIsPrimary() const;
    std::vector<versus::audio::AudioDeviceInfo> listAudioOutputDevices();
#endif
    void setIncludeMicrophone(bool enabled);
    void setMicrophoneMuted(bool muted);
    void muteBroadcast(bool muted);
    void setMicrophoneDeviceId(const std::string &deviceId, std::optional<audio::InputMap> map = std::nullopt);
    void setAudioMixConfig(float primaryGain, float additionalGain, bool limiterEnabled);
    // Configure the next capture session. Remote overrides never replace this baseline.
    bool setAudioEncodingConfig(int bitrateKbps, int channels, bool pcm = false, bool red = false);
    std::string getVideoEncoderName() const;
    std::string getRequestedVideoEncoderMode() const;
    std::string getVideoEncoderCategory() const;
    std::string getVideoEncoderFallbackReason() const;
    std::string getVideoCodecName() const;
    bool isHardwareVideoEncoder() const;
#ifdef __APPLE__
    bool isMicrophoneCaptureActive() const;
#endif
    float getAudioLevelRms() const;
    float getAudioPeak() const;
    float getOutputChannelPeak(size_t channel) const;
    float getPrimaryAudioLevelRms() const;
    float getPrimaryAudioPeak() const;
    float getAdditionalAudioLevelRms() const;
    float getAdditionalAudioPeak() const;
    StreamMetrics getStreamMetrics() const;
    ConnectionHealth getConnectionHealth() const;
    SourceHealth getSourceHealth() const;
    std::shared_ptr<const versus::video::CapturedFrame> getPublisherPreviewFrame();
    std::string buildDiagnosticsJson() const;
    bool writeDiagnosticsJson(const std::string &path) const;
    int refreshPeerTransportsForLocalControl();
    bool setLocalBitrateLimit(int kbps);

    bool isLive() const { return live_; }

    std::string getShareLink() const;
    output::Status getOutputStatus() const;
    bool isExternalOutput() const { return static_cast<bool>(externalOutput_.load()); }
    void onRuntimeEvent(RuntimeEventCallback cb);

  private:
    friend class VersusAppTestAccess;
    struct PeerSession;
    struct PendingDuplicateOfferRecheck;
    enum class DuplicateOfferRecheckDisposition;
    using PeerCallbackOperation =
        std::function<void(const std::shared_ptr<PeerSession> &, uint64_t)>;
    struct PeerCounts {
        int total = 0;
        int hq = 0;
        int lq = 0;
        int activeVideo = 0;
        int activeAudio = 0;
        int packedAlphaWaiting = 0;
        int roomGuests = 0;
        int roomScenes = 0;
        int roomNonGuestViewers = 0;
    };
    struct RoomQualityWarningTicket {
        bool pending = false;
        versus::video::VideoCodec codec = versus::video::VideoCodec::H264;
        uint64_t generation = 0;
    };
    struct DiagnosticsPeerSnapshot {
        std::shared_ptr<PeerSession> peer;
        std::string uuid;
        std::string session;
        std::string streamId;
        std::string candidateType;
        int64_t createdAtMs = 0;
        StreamTier assignedTier = StreamTier::None;
        bool activeVideo = false;
        bool activeAudio = false;
    };
    struct RoomQualityDiagnosticsSnapshot {
        uint64_t generation = 0;
        RoomQualityDecision decision;
        std::string activeRoom;
        versus::video::VideoCodec codec = versus::video::VideoCodec::H264;
        PeerCounts counts;
        std::vector<DiagnosticsPeerSnapshot> peers;
    };
    struct VideoStateSnapshot {
        versus::video::EncoderConfig config;
        int hqWidth = 0;
        int hqHeight = 0;
        std::string encoderName;
        std::string requestedEncoderMode;
        std::string encoderCategory;
        std::string encoderFallbackReason;
        std::string codecName;
        std::string encoderInputFormat;
        bool hardwareEncoder = false;
        bool reusableInput = false;
        bool lqEncoderInitialized = false;
        std::string lqEncoderName;
    };
    struct LifecycleStateSnapshot {
        StartOptions startOptions;
        std::string streamId;
        std::string room;
        std::string password;
        std::string salt;
        std::string remoteControlToken;
        std::string selectedWindowId;
        VideoSourceMode videoSourceMode = VideoSourceMode::Window;
        AudioSourceMode audioSourceMode = AudioSourceMode::SelectedWindow;
        bool includeMicrophone = false;
        std::string microphoneDeviceId;
        std::optional<audio::InputMap> microphoneMap;
#ifdef __linux__
        std::string communicationsOutputDeviceId;
        uint32_t audioProcessId = 0;
        uint64_t audioProcessStartTime = 0;
#endif
        std::string activeMicrophoneSourceName;
    };
    struct PendingRemoteCandidate {
        std::string uuid;
        std::string session;
        std::string candidate;
        std::string mid;
        int mlineIndex = 0;
        int64_t queuedAtMs = 0;
        uint64_t offerGeneration = 0;
        uint64_t transportGeneration = 0;
    };
    void setupCallbacks();
    void startAudioCapture(uint32_t selectedWindowProcessId);
    void handlePrimaryAudioChunk(versus::audio::StreamChunk &&chunk);
    void handleAdditionalAudioChunk(versus::audio::StreamChunk &&chunk);
    void consumeMicrophoneLocked(std::vector<float> &samples, uint32_t channels, int64_t nowMs);
    // Returns the number of mic-only frames prepended before playback.
    size_t mixAdditionalAudioInto(std::vector<float> &samples, uint32_t channels,
                                  int64_t nowMs, int64_t captureTime100ns);
    void applyAudioGain(std::vector<float> &samples, float gain) const;
    void applyAudioLimiter(std::vector<float> &samples) const;
    void updateAudioLevelMeters(const std::vector<float> &samples,
                                std::atomic<float> &rmsTarget,
                                std::atomic<float> &peakTarget);
    void encodeNormalizedAudioLocked(std::vector<float> &normalizedSamples, const audio::StreamChunk &source);
    StreamMetrics buildStreamMetricsSnapshot(
        bool updateRecentWindow,
        const PeerCounts *peerCountsOverride = nullptr) const;
    void resetSourceHealth(VideoSourceMode mode, const std::string &sourceId);
    void updateSourceHealthFromFrame(const versus::video::CapturedFrame &frame);
    void resetMetricsWindow(int64_t nowMs);
    void populateSystemResourceUsage(ConnectionHealth &health) const;
    void setupSignalingCallbacks();
    void installPeerOperationCallbacks(const std::shared_ptr<PeerSession> &peer);
    bool enqueuePeerCallbackOperation(const std::shared_ptr<PeerSession> &peer,
                                      uint64_t clientTransportGeneration,
                                      const char *kind,
                                      GenerationTaggedPeerOperationExecutor::Priority priority,
                                      GenerationTaggedPeerOperationExecutor::Criticality criticality,
                                      std::string coalesceKey,
                                      PeerCallbackOperation operation);
    void handlePeerConnectionState(const std::shared_ptr<PeerSession> &peer,
                                   webrtc::ConnectionState state,
                                   uint64_t clientTransportGeneration);
    void handlePeerDataChannelState(const std::shared_ptr<PeerSession> &peer,
                                    bool open,
                                    uint64_t clientTransportGeneration);
    void startSignalingRecovery();
    void stopSignalingRecoveryThread();
    void startVideoMaintenanceThread();
    void stopVideoMaintenanceThread();
    void startEncodeThread();
    void stopEncodeThread();
    void startAlphaEncodeThread();
    void stopAlphaEncodeThread();
    void clearAlphaEncodeQueues();
    AlphaFrameAdmission queueAlphaEncodeFrame(int width,
                                              int height,
                                              int64_t timestamp,
                                              std::vector<uint8_t> gray);
    void queueAlphaEncoderReconfigure(versus::video::EncoderConfig config);
    bool takeNextAlphaPacket(ExactAlphaFramePacket &packet);
    void reservePeerAlphaAdmissionCutoff(const std::shared_ptr<PeerSession> &peer);
    void refreshPeerTrackObservations(bool observeVideo, bool observeAudio) const;
    bool hasAnyActiveVideoTrack() const;
    bool hasAnyActiveAudioTrack() const;
    void sendAudioPacketToPeers(const versus::webrtc::EncodedAudioPacket &packet);
    bool applyRuntimeVideoControl(int bitrateKbps,
                                  int &width,
                                  int &height,
                                  int fps,
                                  bool vdoScaleResolutionRequest = false,
                                  bool vdoScaleResolutionCover = false);
    bool applyRuntimeAudioControl(int bitrateKbps);
    void handlePeerDataMessage(const std::shared_ptr<PeerSession> &peer, const std::string &message);
    bool tryHandlePeerSignalMessage(const std::shared_ptr<PeerSession> &peer, const std::string &message);
    void announcePackedAlpha(const std::shared_ptr<PeerSession> &peer);
    void sendPeerDataInfo(const std::shared_ptr<PeerSession> &peer, bool includeMiniStats);
    void sendPeerRemoteStats(const std::shared_ptr<PeerSession> &peer);
    void sendPeerAudioOptions(const std::shared_ptr<PeerSession> &peer);
    void sendPeerVideoOptions(const std::shared_ptr<PeerSession> &peer);
    void sendPeerMediaDevices(const std::shared_ptr<PeerSession> &peer);
    void sendPeerConnectionMap(const std::shared_ptr<PeerSession> &requestingPeer,
                               const nlohmann::json &request,
                               bool authorized);
    void sendPeerMediaDeviceChange(const std::shared_ptr<PeerSession> &peer,
                                   const char *kind,
                                   bool ok,
                                   const std::string &deviceId,
                                   const std::string &error);
    bool handleDuplicatePeerOfferRequest(const std::shared_ptr<PeerSession> &peer,
                                         const char *reason);
    bool startDuplicateOfferRecheckScheduler();
    void stopDuplicateOfferRecheckScheduler();
    void resetDuplicateOfferRecheckSchedulerForLive();
    void cancelDuplicateOfferRechecks(bool disableAdmission, const char *reason);
    void cancelDuplicateOfferRecheck(const std::shared_ptr<PeerSession> &peer,
                                     const char *reason);
    bool scheduleDuplicateOfferRecheck(const std::shared_ptr<PeerSession> &peer,
                                       const char *reason);
    void duplicateOfferRecheckSchedulerLoop();
    void runDuplicateOfferRecheck(const PendingDuplicateOfferRecheck &job);
    void completeDuplicateOfferRecheck(
        const PendingDuplicateOfferRecheck &job,
        DuplicateOfferRecheckDisposition disposition,
        const char *detail);
    void cancelDuplicateOfferRecheckJob(
        const PendingDuplicateOfferRecheck &job,
        DuplicateOfferRecheckDisposition disposition,
        const char *detail);
    void handleDuplicateOfferRecheckExecutorCompletion(
        const PendingDuplicateOfferRecheck &job,
        GenerationTaggedPeerOperationExecutor::CompletionDisposition disposition);
    bool dispatchPeerOfferToSignaling(
        const std::shared_ptr<PeerSession> &peer,
        const signaling::SignalOffer &offer,
        uint64_t offerGeneration,
        uint64_t transportGeneration,
        const std::string &reason);
    bool dispatchPeerCandidateToSignaling(
        const std::shared_ptr<PeerSession> &peer,
        const signaling::SignalCandidate &candidate,
        bool relayCandidate);
    bool sendPeerOffer(const std::shared_ptr<PeerSession> &peer, const char *reason, bool rebuildPeerConnection = false);
    void runQueuedPeerTransition(const std::shared_ptr<PeerSession> &peer, const char *trigger);
    void applyPeerAnswer(const std::shared_ptr<PeerSession> &peer,
                         const std::string &sdp,
                         const char *source,
                         const std::string &expectedWireSession = {});
    int renegotiatePeersForH264CodecFallback(const char *reason);
    bool fallbackToH264AfterRejectedVideoAnswer(const std::shared_ptr<PeerSession> &peer, const char *source);
    void applyPeerMediaPlan(const std::shared_ptr<PeerSession> &peer, const char *reason);
    RoomQualityDecision syncRoomQualityDecision();
    RoomQualityDecision commitRoomQualityDecisionLocked(
        const std::string &activeRoom,
        bool requested,
        bool *enteredCodecUnavailable = nullptr,
        uint64_t *committedGeneration = nullptr);
    RoomQualityDecision updateRoomQualityDecisionForCodecLocked(
        bool *enteredCodecUnavailable = nullptr,
        uint64_t *committedGeneration = nullptr);
    RoomQualityDecision roomQualityDecisionSnapshot() const;
    bool lqRoutingAllowedLocked(const RoomQualityDecision &decision) const;
    StreamTier roomQualityPeerTierLocked(
        const std::shared_ptr<PeerSession> &peer,
        const RoomQualityDecision &decision,
        bool lqRoutingAllowed) const;
    void refreshRoomQualityPeerTiersLocked(const RoomQualityDecision &decision);
    void emitRoomQualityCodecUnavailable(const RoomQualityWarningTicket &ticket);
    RoomQualityWarningTicket transitionRoomQualityLifecycle(
        const StartOptions *activationOptions,
        const std::string &sessionSalt);
    void applyPeerInitState(const std::shared_ptr<PeerSession> &peer,
                            bool roleValid,
                            PeerRole role,
                            bool videoEnabled,
                            bool audioEnabled);
    bool applyPeerInitFallbackIfPending(const std::shared_ptr<PeerSession> &peer,
                                        bool videoEnabled,
                                        bool audioEnabled);
    void pruneTimedOutPeerInits(int64_t nowMs);
    bool ensureLqEncoderInitializedLocked(bool directFallback = false);
    bool selectViewerQualityLocked(const std::vector<std::shared_ptr<PeerSession>> &peers, int64_t nowMs);
    void shutdownLqEncoderLocked();
    bool isControlMessageAuthorized(const std::shared_ptr<PeerSession> &peer, const std::string &token) const;
    void recordPeerVideoSendFailure(PeerSession &peer, webrtc::VideoSendFailure reason);
    bool admitViewerKeyframe(int64_t nowMs);
    void adjustVideoRateLocked(const std::vector<std::shared_ptr<PeerSession>> &peers, int64_t nowMs);
    bool encodeAndSendVideoFrame(
        const versus::video::CapturedFrame &frame,
        bool forceKeyframe,
        int64_t outputTimestamp = std::numeric_limits<int64_t>::min(),
        int64_t captureDelay100ns = 0);
    bool adaptHqEncoderToFrameLocked(const versus::video::CapturedFrame &frame, int64_t nowMs);
    std::shared_ptr<const versus::video::CapturedFrame> getCachedVideoFrame();
    std::string makePeerKey(const std::string &uuid, const std::string &session) const;
    std::shared_ptr<PeerSession> findPeerSessionForSignalLocked(const std::string &uuid,
                                                                const std::string &session) const;
    void handlePeerRemoteCandidate(const std::shared_ptr<PeerSession> &peer,
                                   const signaling::SignalCandidate &cand,
                                   const char *source);
    void queuePendingRemoteCandidateLocked(const signaling::SignalCandidate &cand,
                                           int64_t nowMs,
                                           uint64_t offerGeneration = 0,
                                           uint64_t transportGeneration = 0);
    std::vector<PendingRemoteCandidate> takePendingRemoteCandidatesLocked(const std::string &uuid,
                                                                          const std::string &session,
                                                                          int64_t nowMs,
                                                                          uint64_t offerGeneration,
                                                                          uint64_t transportGeneration);
    void drainPendingRemoteCandidates(const std::shared_ptr<PeerSession> &peer,
                                      uint64_t offerGeneration,
                                      uint64_t transportGeneration,
                                      const char *reason);
    void shutdownPeerClientAsync(const std::shared_ptr<PeerSession> &peer);
    void reapCompletedPeerShutdowns();
    void waitForPendingPeerShutdowns();
    void removePeerSession(const std::shared_ptr<PeerSession> &peer, const char *reason);
    void clearPeerSessions();
    void emitRuntimeEvent(const std::string &message, bool fatal);
    void handleVideoFrame(versus::video::CapturedFrame frame);
    void recordPeerEvent(const std::shared_ptr<PeerSession> &peer, const std::string &event) const;
    PeerCounts collectPeerCounts() const;
    RoomQualityDiagnosticsSnapshot roomQualityDiagnosticsSnapshot() const;
    void refreshDiagnosticsTrackObservationsForTesting() const;
    VideoStateSnapshot buildVideoStateSnapshotLocked() const;
    void publishVideoStateSnapshotLocked() const;
    VideoStateSnapshot videoStateSnapshot() const;
    webrtc::SelectedIcePath selectedIcePathSnapshot(ConnectionHealth *health = nullptr) const;
    LifecycleStateSnapshot lifecycleStateSnapshot() const;

    std::atomic<bool> live_{false};
    platform::AtomicSharedPtr<output::Session> externalOutput_;
    std::atomic<bool> capturing_{false};
#ifdef __linux__
    std::atomic<bool> audioReconnectRequested_{false};
    std::atomic<bool> audioReconnectInProgress_{false};
    std::atomic<bool> windowPreview_{false};
#endif
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> reconnecting_{false};
    std::atomic<bool> videoTrackActive_{false};
    enum class FrameQueueMode { Normal, LatestOnly, LowDelay };
    std::atomic<FrameQueueMode> frameQueueMode_{FrameQueueMode::Normal};
    std::atomic<bool> protectAudio_{false}, adaptiveBitrate_{false};
    std::atomic<int64_t> lastViewerRequestMs_{0};
    std::atomic<uint64_t> combinedRequests_{0}, encodeSamples_{0}, encodeUs_{0}, frameWaitUs_{0}, freshSamples_{0};
    std::atomic<int> adaptiveTarget_{0};
    std::atomic<bool> viewerFallback_{false}, allowLiveTuning_{false};
    std::atomic<int> liveLimitKbps_{0};
    int64_t nextViewerSampleMs_ = 0, fallbackRetryMs_ = 0;
    std::atomic<int> fallbackKbps_{0};
    int64_t nextFallbackRateMs_ = 0, nextFallbackRaiseMs_ = 0, nextRateCheckMs_ = 0;
    bool fallbackRateFixed_ = false;
    // Owned by the serialized HQ encode path.
    int64_t nextRateSampleMs_ = 0;
    int congestedSeconds_ = 0, clearSeconds_ = 0;
    uint64_t adaptiveRevision_ = 0;
    std::atomic<bool> pendingGlobalKeyframe_{false};
    std::atomic<bool> captureBackendFailureNotified_{false};
    std::atomic<int64_t> lastKeyframeSendMs_{0};
    std::atomic<int64_t> lastPrimaryAudioChunkMs_{0};
    std::atomic<int64_t> lastAdditionalAudioChunkMs_{0};
    std::atomic<int64_t> lastMixedAudioChunkMs_{0};
    GenerationTaggedPeerOperationExecutor peerOperationExecutor_;
    std::atomic<int64_t> lastPeerOperationOverloadLogMs_{0};
    mutable std::mutex peerCallbackTestHookMutex_;
    std::function<void(const std::string &, uint64_t)> beforePeerCallbackEnqueueForTesting_;
    std::function<bool(const std::string &, const std::string &, uint64_t)>
        peerCallbackOperationForTesting_;
    mutable std::mutex duplicateOfferRecheckTestHookMutex_;
    std::function<void(uint64_t)>
        afterDuplicateOfferRecheckMapInsertForTesting_;
    std::function<void(uint64_t)>
        beforeDuplicateOfferRecheckExecutionForTesting_;
    std::function<void(uint64_t)>
        beforeDuplicateOfferRecheckSendForTesting_;
    StartOptions startOptions_;
    std::string streamId_;
    std::string room_;
    std::string password_;
    std::string salt_;
    std::string remoteControlToken_;
    std::string selectedWindowId_;
    VideoSourceMode videoSourceMode_ = VideoSourceMode::Window;
    std::atomic<int64_t> audioPts100ns_{0};
    audio::SampleClockFraction audioPtsFraction_; // Protected by audioEncodeMutex_.
    std::atomic<float> audioLevelRms_{0.0f};
    std::atomic<float> audioPeak_{0.0f};
    std::array<std::atomic<float>, 6> outputChannelPeaks_{};
    std::atomic<float> primaryAudioLevelRms_{0.0f};
    std::atomic<float> primaryAudioPeak_{0.0f};
    std::atomic<float> additionalAudioLevelRms_{0.0f};
    std::atomic<float> additionalAudioPeak_{0.0f};
    // Negative while muted. After unmute, reject audio captured before this time.
    std::atomic<int64_t> microphoneResume100ns_{0};
    bool microphoneMutedAt(int64_t captureTime100ns) const;
    std::atomic<float> primaryAudioGain_{1.0f};
    std::atomic<float> additionalAudioGain_{1.0f};
    std::atomic<bool> audioLimiterEnabled_{true};
    std::atomic<uint64_t> videoBytesSent_{0};
    std::atomic<uint64_t> audioBytesSent_{0};
    std::atomic<uint64_t> videoFramesCaptured_{0};
    std::atomic<uint64_t> videoFramesSent_{0};
    std::atomic<uint64_t> videoFramesDropped_{0};
    std::atomic<uint64_t> audioPacketsSent_{0};
    std::atomic<uint64_t> videoEncodeFailures_{0};
    std::atomic<uint64_t> videoEncodeTimeouts_{0};
    std::atomic<uint64_t> videoEncodeHardFailures_{0};
    std::atomic<uint64_t> videoSendFailures_{0};
    // Breakdown of peer failures; aggregate also includes external outputs.
    std::array<std::atomic<uint64_t>, static_cast<size_t>(webrtc::VideoSendFailure::Count)>
        peerVideoSendFailures_{};
    std::atomic<uint64_t> alphaPacketsSent_{0};
    std::atomic<uint64_t> alphaEncodeFailures_{0};
    std::atomic<uint64_t> alphaEncodeTimeouts_{0};
    std::atomic<uint64_t> alphaFramesQueued_{0};
    std::atomic<uint64_t> alphaFramesDropped_{0};
    std::atomic<uint64_t> alphaSendFailures_{0};
    std::atomic<uint64_t> audioSendFailures_{0};
    std::atomic<int> audioEncoderBitrateKbps_{defaults::AudioBitrateKbps};
    std::atomic<int> configuredAudioBitrateKbps_{defaults::AudioBitrateKbps};
    std::atomic<int> audioOutputChannels_{2};
    std::atomic<bool> pcmAudio_{false};
    std::atomic<bool> audioRed_{false};
    std::atomic<int64_t> metricsStartMs_{0};
    std::atomic<int> lastSentWidth_{0};
    std::atomic<int> lastSentHeight_{0};
    std::atomic<int> maxViewers_{10};
    std::atomic<bool> remoteControlEnabled_{false};
    std::atomic<int64_t> lastPacketLossWarningMs_{0};
    std::atomic<int64_t> lastAlphaWarningMs_{0};
    std::atomic<int64_t> pliWindowStartMs_{0};
    std::atomic<int> pliWindowCount_{0};
    std::atomic<int64_t> lastCpuWarningMs_{0};
    std::atomic<int> softwareOverloadSamples_{0};
    std::vector<versus::webrtc::IceServerConfig> resolvedIceServers_;
    versus::webrtc::TurnRegistryProvenance resolvedTurnRegistry_;
    versus::webrtc::IceMode iceMode_ = versus::webrtc::IceMode::All;
    std::thread signalingRecoveryThread_;
    std::thread videoMaintenanceThread_;
    std::atomic<bool> videoMaintenanceRunning_{false};
    std::thread encodeThread_;
    std::atomic<bool> encodeThreadRunning_{false};
    std::mutex encodeNotifyMutex_;
    bool encodeFrameReady_ = false;
#ifdef _WIN32
    // Borrowed from the encode worker only during a grace wait, under encodeNotifyMutex_.
    void *encodeWakeEvent_ = nullptr;
#endif
    struct AlphaEncodeJob {
        std::vector<uint8_t> gray;
        int width = 0;
        int height = 0;
        AlphaFrameAdmission admission;
    };
    std::thread alphaEncodeThread_;
    std::atomic<bool> alphaEncodeThreadRunning_{false};
    std::mutex alphaEncodeMutex_;
    std::condition_variable alphaEncodeCV_;
    AlphaEncodeJob pendingAlphaEncodeJob_;
    bool pendingAlphaEncodeJobReady_ = false;
    versus::video::EncoderConfig pendingAlphaEncoderConfig_{};
    bool pendingAlphaEncoderReconfigure_ = false;
    std::mutex alphaEncoderMutex_;
    std::mutex alphaPacketMutex_;
    std::deque<ExactAlphaFramePacket> completedAlphaPackets_;
    uint64_t primaryPacketSequence_ = 0; // Guarded by videoSendMutex_.
    std::atomic<uint64_t> alphaPipelineGeneration_{1};
    AlphaFrameAdmissionTracker alphaFrameAdmissionTracker_{256};
    ExactAlphaFramePairer alphaFramePairer_{16};
    AlphaContractRecoveryController alphaContractRecovery_{1000};
    std::atomic<int64_t> lastAlphaContractDiagnosticMs_{0};
    mutable std::mutex peerSessionsMutex_;
    std::mutex peerShutdownTasksMutex_;
    mutable std::mutex lifecycleStateMutex_;
    mutable std::mutex signalingOpsMutex_;
    mutable std::mutex iceConfigMutex_;
    mutable std::mutex runtimeEventMutex_;
    mutable std::mutex roomQualityDecisionMutex_;
    mutable std::mutex roomQualitySyncTestHookMutex_;
    mutable std::mutex roomQualityArchitectureTestHookMutex_;
    mutable std::mutex additionalAudioMutex_;
    std::mutex audioEncodeMutex_;
    mutable std::mutex healthStateMutex_;
    mutable std::mutex sourceHealthMutex_;
    SourceHealth sourceHealth_;
    mutable std::mutex metricsWindowMutex_;
    mutable int64_t recentMetricsLastMs_ = 0;
    mutable uint64_t recentMetricsLastVideoBytes_ = 0;
    mutable uint64_t recentMetricsLastAudioBytes_ = 0;
    mutable uint64_t recentMetricsLastVideoFrames_ = 0;
    mutable uint64_t recentMetricsLastCaptured_ = 0;
    mutable uint64_t recentMetricsLastDroppedFrames_ = 0;
    mutable double recentVideoBitrateKbps_ = 0.0;
    mutable double recentAudioBitrateKbps_ = 0.0;
    mutable double recentFrameRate_ = 0.0;
    mutable double recentCaptureRate_ = 0.0;
    mutable double recentDroppedFrameRate_ = 0.0;
    mutable bool recentMetricsInitialized_ = false;
    mutable std::mutex systemResourceMutex_;
    mutable bool systemCpuSampleInitialized_ = false;
    mutable uint64_t lastSystemIdleTime_ = 0;
    mutable uint64_t lastSystemKernelTime_ = 0;
    mutable uint64_t lastSystemUserTime_ = 0;
    mutable double lastSystemCpuPercent_ = -1.0;
    std::string lastPeerDisconnectReason_;
    RuntimeEventCallback runtimeEventCallback_;
    std::function<void()> beforeRoomQualityDecisionCommitForTesting_;
    std::function<void()> beforePeerActiveVideoTrackQueryForTesting_;
    std::function<bool()> beforeLqEncoderInitializeForTesting_;
    std::function<void()> duringRoomQualityLifecycleMutationForTesting_;
    std::function<void()> afterRoomQualityLifecycleMutationForTesting_;
    std::function<void()> afterDiagnosticsVideoSnapshotForTesting_;
    std::function<bool()> peerActiveVideoTrackForDiagnosticsTesting_;
    struct PendingCandidate {
        std::string candidate;
        std::string mid;
        int mlineIndex;
        uint64_t clientTransportGeneration = 0;
    };
    struct OfferDispatchObservation {
        uint64_t sequence = 0;
        uint64_t offerGeneration = 0;
        uint64_t transportGeneration = 0;
        std::string wireSession;
        std::string sdpSha256;
        std::string reason;
    };
    struct PeerSession {
        std::string uuid;
        // Immutable owner key. The active VDO.Ninja wire session is separate
        // because a logical UUID owner can replace its PeerConnection.
        std::string session;
        std::string streamId;
        // VDO.Ninja uses this as a routing hint ("local" vs "remote"), not candidate transport type.
        std::string candidateType = "local";
        int64_t createdAtMs = 0;
        bool answerReceived = false;
        bool offerDispatched = false;
        bool roomMode = false;
        std::atomic<bool> initReceived{false};
        std::atomic<bool> roleValid{false};
        std::atomic<PeerRole> role{PeerRole::Unknown};
        std::atomic<StreamTier> assignedTier{StreamTier::None};
        std::atomic<bool> videoEnabled{true};
        std::atomic<bool> audioEnabled{true};
        std::atomic<int64_t> initDeadlineMs{0};
        // Serializes explicit role initialization with the timeout fallback.
        // Recursive entry lets the fallback reuse applyPeerInitState while
        // keeping its pending check and state update atomic.
        std::recursive_mutex initStateMutex;
        std::string peerLabel;
        std::string systemApp;
        std::string systemVersion;
        std::string systemPlatform;
        std::string systemBrowser;
        std::string alphaReceiveMode;
        std::atomic<bool> alphaAllowed{false};
        std::atomic<uint64_t> packedAlphaReadyGeneration{0};
        std::atomic<uint64_t> packedAlphaReplyGeneration{0};
        std::atomic<bool> sawPeerInfoMessage{false};
        std::atomic<bool> waitingForKeyframe{true};
        // Direct viewer quality is owned by the video send thread under videoSendMutex_.
        bool reduced = false, preferReduced = false;
        int impairedSamples = 0, clearSamples = 0;
        double primaryRttMs = -1, fallbackRttMs = -1;
        int delayedSamples = 0;
        int64_t lastSurgeMs = 0, fallbackAfterMs = 0;
        uint64_t qualityGeneration = 0;
        int64_t lastQualitySample = 0, nextPrimaryProbeMs = 0;
        // Wire/RTP clock watermark. This must never be compared with a source
        // capture timestamp because late exact pairs receive a newer wire PTS.
        std::atomic<int64_t> lastPrimaryPtsSent{std::numeric_limits<int64_t>::min()};
        std::atomic<uint64_t> lastAlphaPrimaryEncodedSequence{0};
        // Reserved before any wire send, including failed alpha-first pairs,
        // so a later frame can never reuse a timestamp already exposed to the
        // receiver on either track.
        std::atomic<int64_t> lastVideoWirePtsReserved{std::numeric_limits<int64_t>::min()};
        // Captured-frame watermark reserved by reset/capability transitions.
        // A pair at or before it is pre-transition content even if the pairer
        // later assigns that pair a larger transport PTS.
        std::atomic<int64_t> alphaSourceCutoffTimestamp{std::numeric_limits<int64_t>::min()};
        std::atomic<uint64_t> alphaAdmissionCutoffSequence{0};
        std::atomic<bool> dataChannelOpen{false};
        std::atomic<int64_t> disconnectedSinceMs{0};
        std::atomic<bool> statsContinuous{false};
        std::atomic<bool> lastObservedVideoTrackActive{false};
        std::atomic<bool> lastObservedAudioTrackActive{false};
        std::atomic<int> requestedVideoBitrateKbps{-1};
        std::atomic<int> requestedAudioBitrateKbps{-1};
        std::atomic<bool> renegotiationQueued{false};
        std::atomic<bool> codecFallbackAttempted{false};
        std::atomic<int64_t> lastStateChangeMs{0};
        std::atomic<int> offerCount{0};
        std::atomic<int> recoveryOfferCount{0};
        std::atomic<int> answerCount{0};
        std::atomic<int> localCandidatesSent{0};
        std::atomic<int> localCandidateSendFailures{0};
        std::atomic<int> remoteCandidatesApplied{0};
        std::atomic<int> rejectedControlCount{0};
        std::atomic<uint64_t> videoBytesSent{0};
        std::atomic<uint64_t> videoFramesSent{0};
        std::atomic<uint64_t> audioBytesSent{0};
        std::atomic<uint64_t> audioPacketsSent{0};
        std::atomic<bool> duplicateOfferRecheckPending{false};
        std::atomic<uint64_t> duplicateOfferRechecksScheduled{0};
        std::atomic<uint64_t> duplicateOfferRechecksCoalesced{0};
        std::atomic<uint64_t> duplicateOfferRechecksFired{0};
        std::atomic<uint64_t> duplicateOfferRechecksRebuilt{0};
        std::atomic<uint64_t> duplicateOfferRechecksIgnoredConnected{0};
        std::atomic<uint64_t> duplicateOfferRechecksStale{0};
        std::atomic<uint64_t> duplicateOfferRechecksCanceled{0};
        // Persistent within this logical owner. Admission updates every same-
        // UUID owner so diagnostics retain evidence of even a brief overlap.
        std::atomic<int> uuidOwnerHighWatermark{1};
        // Guards state decisions only. Never hold it across signaling or
        // WebRTC calls, both of which can synchronously re-enter app callbacks.
        std::mutex negotiationMutex;
        // Leases the current client generation across an executor-dispatched
        // App handler and serializes replacement/teardown against that lease.
        // Recursive entry permits a current data-channel handler to request its
        // own restart. Encode/send paths never acquire this mutex.
        std::recursive_mutex callbackOperationMutex;
        // Serializes WebRtcClient use with async teardown. Recursive re-entry
        // is needed for callbacks delivered synchronously by libdatachannel.
        std::recursive_mutex clientOperationMutex;
        // Preserve info-message ordering across the maintenance thread and
        // Control Center handlers so an older snapshot cannot arrive last.
        std::mutex dataInfoSendMutex;
        bool sessionInitializing = true;
        bool removed = false;
        bool offerCreationInProgress = false;
        bool answerApplicationInProgress = false;
        bool mediaPlanApplicationInProgress = false;
        bool transportRetired = false;
        bool queuedOfferTransition = false;
        bool queuedOfferRebuild = false;
        bool queuedMediaPlan = false;
        bool directFailureNoticeEmitted = false;
        std::string queuedOfferReason;
        uint64_t activeOfferGeneration = 0;
        uint64_t activeTransportGeneration = 0;
        uint64_t clientTransportGeneration = 0;
        uint64_t answeredOfferGeneration = 0;
        webrtc::IceMode activeIceMode = webrtc::IceMode::All;
        // Guarded by negotiationMutex. VDO.Ninja assigns one publisher-owned
        // session per PeerConnection, so a full transport replacement rotates
        // this value while ordinary renegotiation retains it.
        std::string activeWireSession;
        std::string lastLocalOfferSdp;
        mutable std::mutex diagnosticsMutex;
        std::string lastConnectionState = "new";
        std::string lastOfferReason;
        std::string lastAnswerSource;
        std::string lastRemovalReason;
        std::string selectedIcePath = "UNKNOWN";
        std::deque<std::string> timeline;
        uint64_t offerDispatchSequence = 0;
        std::deque<OfferDispatchObservation> offerDispatches;
        std::vector<PendingCandidate> pendingCandidates;
        std::unique_ptr<versus::webrtc::WebRtcClient> client;
    };
    enum class DuplicateOfferRecheckDisposition {
        None,
        Stale,
        Connected,
        Rebuilt,
        RebuildFailed,
        Canceled,
        ExecutorEvicted,
        ExecutorRejected,
        ExecutorDropped,
        ExecutorSuperseded,
        ExecutorStale,
        ExecutorThrew,
    };
    struct DuplicateOfferRecheckControl {
        std::mutex barrierMutex;
        bool canceled = false;
        DuplicateOfferRecheckDisposition disposition =
            DuplicateOfferRecheckDisposition::None;
    };
    struct PendingDuplicateOfferRecheck {
        enum class State {
            Waiting,
            Dispatched,
            Canceling,
        };

        std::weak_ptr<PeerSession> peer;
        std::string ownerKey;
        std::string uuid;
        std::string ownerSession;
        std::string activeWireSession;
        std::string reason;
        int64_t deadlineMs = 0;
        uint64_t offerGeneration = 0;
        uint64_t transportGeneration = 0;
        uint64_t clientGeneration = 0;
        uint64_t serial = 0;
        uint64_t schedulerEpoch = 0;
        State state = State::Waiting;
        std::shared_ptr<DuplicateOfferRecheckControl> control;
    };
    std::unordered_map<std::string, std::shared_ptr<PeerSession>> peerSessions_;
    std::unordered_map<std::string, std::vector<PendingRemoteCandidate>> pendingRemoteCandidates_;
    std::mutex duplicateOfferRecheckMutex_;
    std::condition_variable duplicateOfferRecheckCv_;
    std::thread duplicateOfferRecheckThread_;
    std::unordered_map<std::string, PendingDuplicateOfferRecheck>
        duplicateOfferRechecks_;
    bool duplicateOfferRecheckRunning_ = false;
    bool duplicateOfferRecheckStopRequested_ = false;
    bool duplicateOfferRecheckAccepting_ = false;
    uint64_t duplicateOfferRecheckRevision_ = 0;
    uint64_t duplicateOfferRecheckEpoch_ = 0;
    uint64_t duplicateOfferRecheckSerial_ = 0;
    std::vector<std::future<void>> peerShutdownFutures_;
    versus::video::EncoderConfig videoConfig_{};
    mutable std::mutex captureErrorMutex_;
    std::string lastCaptureError_;
    std::atomic<int> configuredVideoBitrateKbps_{defaults::VideoBitrateKbps};
    mutable std::mutex videoSendMutex_;
    // Serialize remote preparations without blocking the output worker.
    std::mutex runtimeVideoControlMutex_;
    mutable std::mutex videoStateSnapshotMutex_;
    mutable VideoStateSnapshot cachedVideoStateSnapshot_;
    std::mutex latestVideoFrameMutex_;
    std::deque<std::shared_ptr<const versus::video::CapturedFrame>> pendingVideoFrames_;
    std::shared_ptr<const versus::video::CapturedFrame> cachedVideoFrame_;
    int activeHqWidth_ = 0;
    int activeHqHeight_ = 0;
    int lastCaptureWidth_ = 0;
    int lastCaptureHeight_ = 0;
    int64_t lastCaptureResizeMs_ = 0;
    int64_t lastHqReconfigureMs_ = 0;
    int64_t lastResizeKeyframeRequestMs_ = 0;
    bool hqAspectLocked_ = false;
    int hardwareEncodeSampleCount_ = 0;
    int hardwareEncodeFailCount_ = 0;
    int hardwareRecoveryAttemptCount_ = 0;
    std::array<int64_t, 2> recentHardwareRestarts_{};
    uint64_t restartHistoryRevision_ = 0;
    bool hardwareAutoFallbackTriggered_ = false;
    int softwareExternalEncodeFailCount_ = 0;
    int64_t softwareExternalFailWindowStartMs_ = 0;
    std::atomic<bool> lqEncoderInitialized_{false};
    int64_t lastLqFrameSlot_ = std::numeric_limits<int64_t>::min(); // videoSendMutex_
    struct RoomQualityState {
        uint64_t generation = 0;
        std::string activeRoom;
        bool roomMode = false;
        versus::video::VideoCodec codec = versus::video::VideoCodec::H264;
        bool alphaWorkflowEnabled = false;
        RoomQualityDecision decision{
            true,
            false,
            RoomQualityReason::NotInRoom};
    };
    RoomQualityState roomQualityState_;
    AudioSourceMode audioSourceMode_ = AudioSourceMode::SelectedWindow;
    bool includeMicrophone_ = false;
    std::string microphoneDeviceId_;
    std::optional<audio::InputMap> microphoneMap_;
#if defined(__linux__) || defined(_WIN32)
    // Protected by lifecycleStateMutex_; retain each failed input independently
    // until recovery or the end of the capture session.
    std::string microphoneAudioWarning_;
#endif
#ifdef __linux__
    std::string primaryAudioWarning_;
    bool microphoneIsPrimary_ = false;
    void setAudioCaptureWarning(const std::string &message, bool microphone);
    std::string communicationsOutputDeviceId_;
    uint32_t audioProcessId_ = 0;
    uint64_t audioProcessStartTime_ = 0;
#endif
    std::string activeMicrophoneSourceName_ = "none";
    std::deque<float> additionalAudioBuffer_;
    // Protected by additionalAudioMutex_ with the microphone queue.
    struct {
        size_t reserveFrames = 0;
        size_t playbackFrames = 0;
        int64_t lastStallMs = 0;
        unsigned catchUpPhase = 0;
        int64_t atFloorSinceMs = 0;
        int64_t primaryEnd100ns = 0;
    } micOverlap_;
    uint32_t additionalAudioSampleRate_ = 0;
    uint32_t additionalAudioChannels_ = 0;

    versus::video::WindowCapture windowCapture_;
#ifdef _WIN32
    // Owned by the maintenance worker between startup and its join in Stop.
    video::GameSelection game_;
    video::GameWindow activeGame_;
    std::atomic<bool> gameReady_{true};
    std::mutex gameFrameMutex_;
    std::optional<video::CapturedFrame> pendingGameFrame_;
    bool startGameWindow(const video::GameWindow &window, const video::EncoderConfig &config);
    void releaseGameFrames();
    bool startGameAudio(uint32_t pid);
    void suspendGame();
    bool resumeGame(const video::GameWindow &window);
#endif
    versus::video::SpoutCapture spoutCapture_;
#ifdef __APPLE__
    versus::platform::MacSyphonCapture syphonCapture_;
    std::atomic<bool> syphonPremultiplied_{false};
#endif
    versus::video::CameraCapture cameraCapture_;
    versus::video::VideoEncoder videoEncoder_;
    versus::video::VideoEncoder videoEncoderLq_;
    versus::video::VideoEncoder videoEncoderAlpha_;
    std::vector<uint8_t> alphaGrayBuffer_;
    versus::audio::WindowAudioCaptureCore audioCapture_;
    versus::audio::AudioResamplerState primaryAudioResampler_;
    versus::audio::AudioResamplerState additionalAudioResampler_;
    versus::audio::WindowAudioCaptureCore microphoneAudioCapture_;
    versus::audio::OpusEncoder opusEncoder_;
    versus::audio::OpusEncoder stereoFallbackEncoder_;
    versus::audio::PcmEncoder pcmEncoder_;
    versus::signaling::VdoSignaling signaling_;
};

}  // namespace versus::app

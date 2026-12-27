#pragma once

#include "versus/media_defaults.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace versus::video {

struct CapturedFrame;

enum class VideoCodec {
    H264,
    H265,
    VP8,
    VP9,
    AV1
};

enum class HardwareEncoder {
    None,
    NVENC,
    QuickSync,
    AMF,
    VideoToolbox,
    VAAPI,
    V4L2
};

enum class AlphaBackgroundMode {
    None,
    Chroma,
    Opaque
};

enum class EncodeFailureKind {
    None,
    Timeout,
    Backpressure,
    OutputStalled,
    ProcessExited,
    IoFailure,
    InvalidInput,
    Unsupported,
    // Input was accepted, but the bounded pipeline needs its next input before
    // returning a packet. This is neither a timeout nor an encode failure.
    OutputPending,
    // The external process exited and no replacement pipeline is running.
    RestartFailed
};

struct EncoderConfig {
    VideoCodec codec = VideoCodec::H264;
#ifdef __APPLE__
    HardwareEncoder preferredHardware = HardwareEncoder::VideoToolbox;
#else
    HardwareEncoder preferredHardware = HardwareEncoder::NVENC;
#endif
    // Auto is vendor-neutral and may fall back to software. When this is true,
    // preferredHardware is a strict user selection and may not change category.
    bool explicitEncoderSelection = false;
    bool forceFfmpegNvenc = false;
    std::string ffmpegPath;
    std::string ffmpegOptions;
    // Dual-track alpha receivers consume the alpha frame already cached for
    // the primary frame's RTP timestamp. Startup/recovery therefore requires
    // every VP9 packet from both protected tracks to be independently
    // decodable; user FFmpeg options may not weaken this contract.
    bool requireEveryFrameKeyframe = false;
    bool enableAlpha = false;
    // Logical width/height remain unchanged; the backend encodes [RGB | alpha].
    bool packedAlpha = false;
    bool spoutPremultiplied = false;
    AlphaBackgroundMode alphaBackgroundMode = AlphaBackgroundMode::None;
    uint8_t alphaBackgroundRed = 0;
    uint8_t alphaBackgroundGreen = 255;
    uint8_t alphaBackgroundBlue = 0;
    int width = defaults::VideoWidth;
    int height = defaults::VideoHeight;
    int frameRate = defaults::VideoFps;
    int bitrate = defaults::VideoBitrateKbps;
    int minBitrate = defaults::VideoBitrateKbps / 2;
    int maxBitrate = defaults::VideoBitrateKbps;
    int gopSize = defaults::VideoFps;
    int bFrames = 0;
    bool lowLatency = true;
    bool operator==(const EncoderConfig &) const = default;
};

struct EncodedPacket {
    std::vector<uint8_t> data;
    // Identity of the CapturedFrame that produced this packet. This remains
    // independent of backend encoder PTS/DTS, which may be a private frame
    // counter or otherwise diverge between primary and alpha encoders.
    int64_t sourceTimestamp = std::numeric_limits<int64_t>::min();
    int64_t pts = 0;
    int64_t dts = 0;
    bool isKeyframe = false;
    VideoCodec codec = VideoCodec::H264;
};

struct FfmpegProbeInfo {
    bool resolved = false;
    bool bundled = false;
    bool userOverride = false;
    bool hasLibvpxVp9 = false;
#ifdef _WIN32
    bool hasLibkvazaar = false;
#endif
#if defined(__APPLE__) || defined(__linux__)
    bool hasLibaomAv1 = false;
#endif
    bool gplEnabled = false;
    bool nonfreeEnabled = false;
    std::string path;
    std::string version;
    std::string configuration;
    std::string error;
};

namespace detail {

bool buildPackedAlphaFrame(const CapturedFrame &source, int width, int height, CapturedFrame &packed);

struct FfmpegOptionPolicyResult {
    std::vector<std::string> args;
    std::vector<std::string> rejectedOptions;
};

enum class H264BitstreamFormat {
    Auto,
    AnnexB,
    Avcc,
};

// Reports whether an H.264 access unit contains an IDR VCL NAL. Parameter-set
// NALs alone are configuration, not random-access pictures.
bool h264AccessUnitIsKeyframe(
    const std::vector<uint8_t> &accessUnit,
    H264BitstreamFormat format = H264BitstreamFormat::Auto);

// Dependency-injected orchestration used by the Media Foundation path after a
// warm-up packet has been observed. The callbacks are also an observation seam
// for proving that a warmed activation can never become the live encoder.
struct MediaFoundationWarmupLifecycle {
    std::function<void()> releaseWarmedTransform;
    std::function<bool()> shutdownActivation;
    std::function<bool()> activateFreshTransform;
    std::function<bool()> configureFreshTransform;
    std::function<void()> clearLiveIdentityState;
};

bool prepareFreshMediaFoundationEncoderAfterWarmup(
    const MediaFoundationWarmupLifecycle &lifecycle);

// The external FFmpeg process can continue consuming stdin while producing no
// stdout. Bound source identities independently of the small input queue so a
// stalled encoder cannot grow memory indefinitely or later mislabel output.
class BoundedSourceTimestampQueue {
  public:
    explicit BoundedSourceTimestampQueue(std::size_t capacity = 16);

    bool tryPush(int64_t sourceTimestamp);
    bool tryPop(int64_t &sourceTimestamp);
    void clear();
    std::size_t size() const;
    std::size_t capacity() const;

  private:
    std::size_t capacity_;
    std::deque<int64_t> timestamps_;
};

// Appends only explicitly timing-neutral custom options in protected mode,
// then appends mandatory values last. Unknown/current-future FFmpeg aliases
// therefore cannot weaken codec, GOP, latency, topology, or frame identity.
FfmpegOptionPolicyResult appendProtectedVp9Options(
    std::vector<std::string> baseArgs,
    const std::vector<std::string> &customArgs);

// IVF carries raw codec frames. These helpers derive random-access status from
// the encoded payload rather than trusting the configured GOP intent.
bool vp9FrameIsKeyframe(const std::vector<uint8_t> &packet);
bool ivfFrameIsKeyframe(VideoCodec codec, const std::vector<uint8_t> &packet);
bool protectedVp9RuntimeContractHealthy(bool initialized,
                                        bool requireEveryFrameKeyframe,
                                        VideoCodec activeCodec,
                                        const std::string &activeEncoderName,
                                        bool mostRecentProtectedPacketHealthy);

// A vendor-neutral Media Foundation MFT can be enumerated as hardware even
// when the requested NVIDIA MFT failed. Use the bundled FFmpeg NVENC path to
// preserve the user's explicit NVENC choice in that case.
bool shouldRetryH264NvencWithFfmpeg(const EncoderConfig &config,
                                    const std::string &activeEncoderName,
                                    bool hardwareEncoderActive);

}  // namespace detail

class VideoEncoder {
  public:
    VideoEncoder();
    ~VideoEncoder();

    // Optional handover input primes a bounded, discarded prefix. Initialization
    // succeeds only after verifying it; the next fresh input starts live output.
    bool initialize(const EncoderConfig &config, const CapturedFrame *handoverFrame = nullptr);
    void shutdown();
    // Caller must exclude encode/configuration calls on both instances.
    // Callbacks remain attached to their public encoder object.
    void swapPipeline(VideoEncoder &other);
    uint64_t configurationRevision() const { return configurationRevision_; }

    // True returns a packet. False with OutputPending means input was accepted
    // and another input is needed; callers must not count that as a failure.
    bool encode(const CapturedFrame &frame, EncodedPacket &packet);
    // Encodes using the frame's normal timing while attaching an explicit,
    // caller-owned source identity to the eventual delayed output packet.
    bool encodeWithSourceTimestamp(const CapturedFrame &frame,
                                   EncodedPacket &packet,
                                   int64_t sourceTimestamp);
    // A live output can repeat one captured image at several presentation
    // times. Supply that output clock separately from the opaque source token
    // and the capture timestamp. Mac x264 requires nonnegative, increasing
    // presentation times in 100 ns units. Backends with private CFR clocks retain them.
    // Single-tier senders can accept a second complete packet when catching
    // up with a delayed encoder. Send it immediately after the first, in order.
    bool encodeWithSourceTimestamp(const CapturedFrame &frame,
                                   EncodedPacket &packet,
                                   int64_t sourceTimestamp,
                                   int64_t presentationTimestamp,
                                   bool allowInputBufferReuse = false,
                                   EncodedPacket *nextPacket = nullptr);
    void setBitrate(int kbps);
    bool tryLiveBitrate(int kbps);
    void requestKeyframe();
    bool guaranteesEveryFrameKeyframe() const;
    VideoCodec activeCodec() const;
    std::string activeCodecName() const;
    std::string activeEncoderName() const;
    std::string requestedEncoderMode() const;
    std::string activeEncoderCategory() const;
    std::string encoderFallbackReason() const;
    std::string activeInputFormatName() const;
    bool isHardwareEncoderActive() const;
    bool supportsInputBufferReuse() const;
    EncodeFailureKind lastEncodeFailureKind() const;

    static std::string resolveFfmpegPath(const std::string &configuredPath = {});
    static FfmpegProbeInfo probeFfmpeg(const std::string &configuredPath = {});
    // Diagnostics must not launch a process or wait for an in-flight probe.
    static FfmpegProbeInfo completedFfmpegProbe(const std::string &configuredPath = {});

    using PacketCallback = std::function<void(const EncodedPacket &)>;
    void setPacketCallback(PacketCallback cb) { packetCallback_ = std::move(cb); }

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    EncoderConfig config_;
    EncoderConfig requestedConfig_;
    PacketCallback packetCallback_;
    bool initialized_ = false;
    uint64_t configurationRevision_ = 0;
    std::string fallbackReason_;
    std::unique_ptr<CapturedFrame> packedFrame_;
    std::atomic<bool> protectedPacketContractHealthy_{false};
};

}  // namespace versus::video

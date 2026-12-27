#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace versus::audio {

struct AudioSessionInfo {
    uint32_t sessionId = 0;
    uint32_t processId = 0;
    std::string executableName;
    std::string displayName;
    bool active = false;
    bool isSystemSounds = false;
    uint64_t processStartTime = 0; // Linux /proc birth tick; zero on other platforms.
};

struct AudioDeviceInfo {
    std::string id;
    std::string name;
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint32_t bitsPerSample = 0;
    uint32_t validBitsPerSample = 0;
    bool floatingPoint = false;
    bool isDefault = false;
};

struct WindowInfo {
    uint64_t id = 0;
    uint32_t processId = 0;
    std::string title;
    std::string executableName;
};

struct CaptureResult {
    bool success = false;
    bool usingProcessLoopback = false;
    uint32_t sampleRate = 48000;
    uint32_t channels = 2;
    std::string error;
    std::vector<std::string> inputNames;
    bool pending = false; // ASIO worker is waiting for this exact driver to return.
};

enum class InputState { Reopening, Reopened, Stalled, Resumed, Failed, RateMismatch, RateRecovered };
inline constexpr char AsioRateWarning[] =
    "ASIO is delivering audio at an unexpected rate. Audio may break up. "
    "Close other audio apps, check the buffer size and restart capture.";
// Sent on the capture worker, outside the driver's real-time callback.
// Reopened carries the new format and hardware input labels.
using InputStatusCallback = std::function<void(InputState, const CaptureResult &)>;

struct StreamChunk {
    std::vector<float> samples;
    uint32_t sampleRate = 48000;
    uint32_t channels = 2;
    // Shared media-clock time of the first sample, in 100-ns units; zero if unavailable.
    // Windows uses QPC; Mac maps the CoreMedia host clock onto the shared clock.
    int64_t captureTime100ns = 0;
    // Duration of known missing input immediately before this chunk.
    int64_t droppedDuration100ns = 0;
};

enum class DefaultAudioEndpoint {
    MultimediaOutput,
    CommunicationsOutput,
    MultimediaInput,
    CommunicationsInput
};

class WindowAudioCaptureCore {
  public:
    using StreamCallback = std::function<void(StreamChunk &&)>;

    WindowAudioCaptureCore();
    ~WindowAudioCaptureCore();

    std::vector<WindowInfo> GetWindowList();
    std::vector<AudioSessionInfo> GetAudioSessions();
    std::vector<AudioDeviceInfo> GetInputDevices();

    CaptureResult StartCapture(uint32_t processId);
    CaptureResult StartStreamCapture(uint32_t processId, StreamCallback callback, uint32_t channels = 2);
#ifdef __linux__
    std::vector<AudioDeviceInfo> GetOutputDevices();
    CaptureResult StartOutputDeviceStreamCapture(const std::string &deviceId, StreamCallback callback);
    CaptureResult StartProcessStreamCapture(uint32_t processId, uint64_t processStartTime, StreamCallback callback);
#endif
    CaptureResult StartDefaultEndpointCapture(DefaultAudioEndpoint endpoint);
    CaptureResult StartDefaultEndpointStreamCapture(DefaultAudioEndpoint endpoint, StreamCallback callback);
    CaptureResult StartInputDeviceStreamCapture(const std::string &deviceId, StreamCallback callback,
                                                InputStatusCallback status = {});
    void StopCapture();

    std::vector<float> DrainAudioBuffer();
    bool IsCapturing() const;

  private:
#ifdef __APPLE__
    struct MacImpl;
    std::unique_ptr<MacImpl> mac_;
#elif defined(__linux__)
    struct LinuxImpl;
    std::unique_ptr<LinuxImpl> linux_;
#endif
    CaptureResult StartProcessLoopback(uint32_t processId, uint32_t channels = 2);
    CaptureResult StartDefaultEndpoint(DefaultAudioEndpoint endpoint);
    CaptureResult StartInputDevice(const std::string &deviceId);
    void CaptureLoop();
    void AppendSamples(const float *samples, size_t count, int64_t captureTime100ns = 0);

    std::mutex mutex_;
    std::vector<float> audioBuffer_;
    std::thread captureThread_;
    std::atomic<bool> capturing_{false};
    std::atomic<bool> usingProcessLoopback_{false};
    uint32_t sampleRate_ = 48000;
    uint32_t channels_ = 2;
    uint32_t bitsPerSample_ = 32;
    uint32_t validBitsPerSample_ = 32;
    bool isFloatFormat_ = true;
    bool sampleFormatKnown_ = true;
    size_t maxBufferSamples_ = 48000 * 2 * 15;
    std::mutex callbackMutex_;
    StreamCallback streamCallback_;
    std::atomic<bool> streaming_{false};
    bool coInitialized_ = false;
    bool roInitialized_ = false;

#ifdef _WIN32
    void *audioClient_ = nullptr;
    void *captureClient_ = nullptr;
    void *sampleReadyEvent_ = nullptr;
    void *stopEvent_ = nullptr;
#endif
};

}  // namespace versus::audio

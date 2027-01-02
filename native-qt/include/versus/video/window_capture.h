#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <QPixmap>

namespace versus::video {

struct WindowInfo {
    std::string id;
    std::string name;
    std::string executableName;
    uint32_t processId = 0;
    int width = 0;
    int height = 0;
#ifdef _WIN32
    bool minimized = false;
#endif
};

#ifdef _WIN32
struct GameWindow {
    std::string id;
    std::wstring path;
    std::wstring windowClass;
    uint32_t pid = 0;
    uint64_t created = 0;
    uint64_t observed = 0;
    bool minimized = false;
    bool fullscreen = false;
    bool sameInstance(const GameWindow &other) const;
};

struct GameSelection {
    GameWindow selected;
    GameWindow firstWindow;
    std::vector<std::wstring> alsoAllow;
    bool fullscreenOnly = false;
    bool follow = false;
    GameWindow findReplacement() const;
};

GameWindow identifyGameWindow(const std::string &id);
#endif

const WindowInfo *findBestWindowMatch(const std::vector<WindowInfo> &windows, const std::string &filter);

struct CapturedFrame {
    std::vector<uint8_t> data;
    int width = 0;
    int height = 0;
    int stride = 0;
    int64_t timestamp = 0;
    enum class Format { BGRA, NV12, I420, Gray } format = Format::BGRA;
    int64_t published100ns = 0; // Local delivery clock, independent of the device's presentation timestamp.
};

namespace detail {

class CaptureFramePacer {
  public:
    explicit CaptureFramePacer(int targetFps = 0);

    void reset(int targetFps);
    bool shouldAdmit(std::chrono::steady_clock::time_point now);

  private:
    std::chrono::steady_clock::duration interval_{};
    std::chrono::steady_clock::time_point lastRefill_{};
    double credits_ = 2.0;
    bool scheduled_ = false;
};

bool frameAdmissionAllowed(const std::function<bool()> &admissionCallback);

}  // namespace detail

#ifdef __linux__
struct DesktopCaptureOptions {
    bool showCursor = false;
    bool rememberSource = false;
    int cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
    std::string settingsFile;
};
#endif

class WindowCapture {
  public:
    using FrameCallback = std::function<void(CapturedFrame)>;
    using FrameAdmissionCallback = std::function<bool()>;

    WindowCapture();
    ~WindowCapture();

    std::vector<WindowInfo> getWindows();
    WindowInfo *findWindowByName(const std::string &partialName);

    bool startCapture(const std::string &windowId,
                      int width,
                      int height,
                      int fps,
                      bool preserveAlpha = false);
    void stopCapture();
#ifdef __linux__
    // Reset only before scheduling a new startup. Cancellation is safe from
    // the UI thread; the startup worker retains ownership of all cleanup.
    void setDesktopOptions(const DesktopCaptureOptions &options);
    void prepareCaptureStart();
    void cancelCaptureStart();
    bool captureStartCancelled() const;
#endif
    bool isCapturing() const;
    std::string lastError() const;
    bool usingCompatibilityCapture() const;
    void setFrameRate(int fps);
#ifdef __APPLE__
    // Temporary ScreenCaptureKit suspension retains the native session and
    // resumes only after a fresh complete frame, unlike a stopped source.
    bool isSuspended() const;
    // Grow the native capture canvas for higher-resolution output. A smaller
    // request keeps existing detail (including a room's independent LQ tier).
    // Updates are bounded; a failed/indeterminate update stops this generation.
    bool ensureFrameSize(int width, int height);
#endif

    void setFrameCallback(FrameCallback cb);
#ifdef _WIN32
    static std::vector<WindowInfo> pickerWindows();
    bool startGame(const GameWindow &window, bool fullscreenOnly, int width, int height, int fps, bool preserveAlpha);
    // Call from the frame callback to return the pixels after the last reader.
    std::shared_ptr<const CapturedFrame> shareReadback(CapturedFrame frame);
#endif
    void setFrameAdmissionCallback(FrameAdmissionCallback cb);
    uint64_t framesSkippedBeforeReadback() const;

    // Capture a static thumbnail of a window (does not require active capture)
    static QPixmap captureWindowThumbnail(const std::string &windowId, int maxWidth = 120, int maxHeight = 68);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    FrameCallback frameCallback_;
    FrameAdmissionCallback frameAdmissionCallback_;
    std::atomic<bool> capturing_{false};
};

}  // namespace versus::video

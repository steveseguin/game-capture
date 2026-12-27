#include "versus/video/spout_capture.h"
#include "versus/video/alpha_conversion.h"
#include "versus/video/frame_waiter.h"
#include "versus/video/readback_cache.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include <spdlog/spdlog.h>

#ifdef _WIN32
#ifdef VERSUS_USE_SPOUT
#include <SpoutLibrary.h>
#endif
#endif

namespace versus::video {

namespace {

#if defined(_WIN32) && defined(VERSUS_USE_SPOUT)
// Without a sender counter, two free-running clocks can repeatedly race
// the same texture update. A sparse sample is only a scheduling hint. It
// never decides whether to publish, reconnect or reuse a frame.
class SpoutReadTiming {
  public:
    bool adjust(const uint8_t *pixels, unsigned width, unsigned height, int fps) {
        if (cooldown_ > 0) {
            --cooldown_;
            return false;
        }
        bool changed = false;
        // Stagger the grid so that narrow moving edges and horizontal
        // stripes aren't always between the same sample rows or columns.
        size_t i = 0;
        for (unsigned y = 0; y < 16; ++y) {
            for (unsigned x = 0; x < 32; ++x) {
                const size_t sy = (32 * y + (11 * x) % 32) * height / 512;
                const size_t sx = (16 * x + (7 * y) % 16) * width / 512;
                uint32_t sample;
                std::memcpy(&sample, pixels + 4 * (sy * width + sx), 4);
                changed |= sample != previous_[i];
                previous_[i++] = sample;
            }
        }

        // Require a second repeat amid motion. Static content and
        // steady half-rate sources stay below the threshold. Shift once per
        // second, then start a fresh observation window.
        history_ = static_cast<uint16_t>((history_ << 1) | (changed ? 1 : 0));
        if (observed_ < 16) {
            ++observed_;
            return false;
        }
        if ((history_ & 3) != 2) return false;
        const int changes = std::popcount(history_);
        if (changes < 10 || changes > 14) return false;
        observed_ = 0;
        cooldown_ = fps;
        return true;
    }

  private:
    std::array<uint32_t, 32 * 16> previous_{};
    uint16_t history_ = 0;
    int observed_ = 0;
    int cooldown_ = 0;
};

bool parseSpoutDuplicateSuffix(
    const std::string &name,
    const std::string &baseName,
    int &suffix) {
    const std::string prefix = baseName + "_";
    if (name.size() <= prefix.size() ||
        name.compare(0, prefix.size(), prefix) != 0) {
        return false;
    }

    const std::string suffixText = name.substr(prefix.size());
    if (suffixText.empty() ||
        !std::all_of(suffixText.begin(), suffixText.end(), [](unsigned char ch) {
            return std::isdigit(ch) != 0;
        })) {
        return false;
    }

    try {
        suffix = std::stoi(suffixText);
    } catch (...) {
        return false;
    }
    return suffix > 0;
}

WindowInfo makeSenderInfo(SPOUTLIBRARY *spout, const char *name) {
    WindowInfo info;
    if (!name || !*name) {
        return info;
    }

    unsigned int width = 0;
    unsigned int height = 0;
    HANDLE shareHandle = nullptr;
    DWORD format = 0;
    if (spout && spout->GetSenderInfo(name, width, height, shareHandle, format)) {
        info.width = static_cast<int>(width);
        info.height = static_cast<int>(height);
    }
    info.id = name;
    info.name = name;
    info.executableName = "Spout2 sender";
    info.processId = 0;
    return info;
}
#endif

}  // namespace

struct SpoutCapture::Impl {
    detail::ReadbackCache readbackCache;
#if defined(_WIN32) && defined(VERSUS_USE_SPOUT)
    std::thread captureThread;
    std::mutex initMutex;
    std::condition_variable initCV;
    std::vector<uint8_t> pixelBuffer;
    std::string activeSenderName;
    unsigned int senderWidth = 0;
    unsigned int senderHeight = 0;
    DWORD senderFormat = 0;
    std::atomic<int> targetFps{60};
    bool initDone = false;
    bool initSucceeded = false;
#endif
};

SpoutCapture::SpoutCapture()
    : impl_(std::make_unique<Impl>()) {}

SpoutCapture::~SpoutCapture() {
    stopCapture();
}

std::vector<WindowInfo> SpoutCapture::getSenders() {
    std::vector<WindowInfo> senders;
#if defined(_WIN32) && defined(VERSUS_USE_SPOUT)
    SPOUTLIBRARY *spout = GetSpout();
    if (!spout) {
        return senders;
    }

    const int count = std::max(0, spout->GetSenderCount());
    senders.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        char name[256]{};
        if (!spout->GetSender(i, name, static_cast<int>(sizeof(name)))) {
            continue;
        }
        WindowInfo info = makeSenderInfo(spout, name);
        if (!info.id.empty()) {
            senders.push_back(std::move(info));
        }
    }
    spout->Release();
#endif
    return senders;
}

bool SpoutCapture::startCapture(const std::string &senderName, int, int, int fps, bool premultiplied) {
#if !defined(_WIN32) || !defined(VERSUS_USE_SPOUT)
    (void)senderName;
    (void)premultiplied;
    (void)fps;
    spdlog::warn("[SpoutCapture] Spout2 support is not available in this build");
    return false;
#else
    if (senderName.empty()) {
        spdlog::warn("[SpoutCapture] Cannot start without a sender name");
        return false;
    }

    if (capturing_.load(std::memory_order_acquire)) {
        stopCapture();
    }

    SPOUTLIBRARY *probe = GetSpout();
    if (!probe) {
        spdlog::warn("[SpoutCapture] GetSpout failed");
        return false;
    }

    unsigned int width = 0;
    unsigned int height = 0;
    HANDLE shareHandle = nullptr;
    DWORD format = 0;
    const bool foundSender = probe->GetSenderInfo(senderName.c_str(), width, height, shareHandle, format);
    probe->Release();
    if (!foundSender ||
        width == 0 ||
        height == 0) {
        spdlog::warn("[SpoutCapture] Sender '{}' was not found", senderName);
        return false;
    }

    impl_->activeSenderName = senderName;
    impl_->senderWidth = width;
    impl_->senderHeight = height;
    impl_->senderFormat = format;
    impl_->targetFps = std::clamp(fps > 0 ? fps : 60, 1, 120);
    {
        std::lock_guard<std::mutex> lock(impl_->initMutex);
        impl_->initDone = false;
        impl_->initSucceeded = false;
    }

    capturing_.store(true, std::memory_order_release);
    impl_->captureThread = std::thread([this, premultiplied]() {
        SPOUTLIBRARY *receiver = GetSpout();
        bool initSucceeded = false;
        if (!receiver) {
            spdlog::warn("[SpoutCapture] GetSpout failed on capture thread");
        } else if (!receiver->CreateOpenGL(nullptr)) {
            spdlog::warn("[SpoutCapture] CreateOpenGL failed");
        } else {
            receiver->SetReceiverName(impl_->activeSenderName.c_str());
            initSucceeded = true;
        }

        {
            std::lock_guard<std::mutex> lock(impl_->initMutex);
            impl_->initSucceeded = initSucceeded;
            impl_->initDone = true;
        }
        impl_->initCV.notify_one();

        if (!initSucceeded) {
            if (receiver) {
                receiver->Release();
            }
            capturing_.store(false, std::memory_order_release);
            return;
        }

        spdlog::info("[SpoutCapture] Started sender='{}' {}x{} format={}",
                     impl_->activeSenderName,
                     impl_->senderWidth,
                     impl_->senderHeight,
                     impl_->senderFormat);

        int receiveFailureCount = 0;
        int previousFps = 0;
        long lastSenderFrame = -1;
        auto nextCaptureDue = std::chrono::steady_clock::now();
        auto nextSenderInfoPoll = nextCaptureDue;
        auto lastFreshFrame = nextCaptureDue;
        detail::FrameWaiter frameWaiter;
        // Direct readback holds the sender texture. Budget by pixel rate
        // (1080p120, 1440p60 or 4K30), then defer to actual read times.
        const bool canBuffer = receiver->GetBufferMode();
        const auto directReadFits = [&](int fps) {
            const uint64_t pixels = uint64_t(impl_->senderWidth) * impl_->senderHeight;
            return pixels <= 3840u * 2160u && pixels * fps <= 1920u * 1080u * 120u;
        };
        const bool forceCpu = receiver->GetCPUmode();
        bool cpuShare = false;
        bool textureReady = false;
        bool firstRead = true;
        unsigned slowReads = 0;
        std::chrono::steady_clock::time_point retryDirectAt{};
        auto retryDelay = std::chrono::seconds(1);
        std::deque<std::chrono::steady_clock::time_point> bufferedReads;
        SpoutReadTiming readTiming;
        const std::string requestedSenderName = impl_->activeSenderName;
        struct SenderMetadata {
            std::string name;
            unsigned int width = 0;
            unsigned int height = 0;
            DWORD format = 0;
        };
        // The opened D3D texture is authoritative for pixel storage. Compare
        // polls only to advertised metadata: e.g. DX9 formats can be reported
        // as different DXGI formats after opening the shared texture.
        SenderMetadata advertised{impl_->activeSenderName, impl_->senderWidth,
                                  impl_->senderHeight, impl_->senderFormat};
        auto getSenderMetadata = [&](const std::string &name, SenderMetadata &metadata) {
            unsigned int width = 0;
            unsigned int height = 0;
            HANDLE shareHandle = nullptr;
            DWORD format = 0;
            if (name.empty() ||
                !receiver->GetSenderInfo(name.c_str(), width, height, shareHandle, format) ||
                width == 0 ||
                height == 0) {
                return false;
            }

            metadata.name = name;
            metadata.width = width;
            metadata.height = height;
            metadata.format = format;
            return true;
        };
        auto findReconnectTarget = [&](SenderMetadata &metadata) {
            // GetSenderCount cleans orphaned Spout sender names before we query.
            receiver->GetSenderCount();

            if (impl_->activeSenderName != requestedSenderName &&
                getSenderMetadata(impl_->activeSenderName, metadata)) {
                return true;
            }
            if (getSenderMetadata(requestedSenderName, metadata)) {
                return true;
            }

            const int count = std::max(0, receiver->GetSenderCount());
            SenderMetadata bestMatch;
            int bestSuffix = -1;
            for (int i = 0; i < count; ++i) {
                char name[256]{};
                if (!receiver->GetSender(i, name, static_cast<int>(sizeof(name)))) {
                    continue;
                }
                int suffix = 0;
                SenderMetadata candidate;
                if (parseSpoutDuplicateSuffix(name, requestedSenderName, suffix) &&
                    getSenderMetadata(name, candidate) &&
                    suffix > bestSuffix) {
                    bestSuffix = suffix;
                    bestMatch = std::move(candidate);
                }
            }

            if (bestSuffix > 0) {
                metadata = std::move(bestMatch);
                return true;
            }
            return false;
        };
        auto reconnectToActiveSender = [&](const char *reason, bool force) {
            SenderMetadata metadata;
            if (!findReconnectTarget(metadata)) {
                return false;
            }
            if (!force && impl_->senderWidth && impl_->senderHeight &&
                metadata.name == advertised.name &&
                metadata.width == advertised.width &&
                metadata.height == advertised.height &&
                metadata.format == advertised.format) {
                return false;
            }

            textureReady = false;
            receiver->ReleaseReceiver();
            receiver->SetReceiverName(metadata.name.c_str());
            advertised = metadata;
            impl_->activeSenderName = metadata.name;
            impl_->senderWidth = metadata.width;
            impl_->senderHeight = metadata.height;
            impl_->senderFormat = metadata.format;
            spdlog::info("[SpoutCapture] {} sender='{}' {}x{} format={}",
                         reason,
                         impl_->activeSenderName,
                         impl_->senderWidth,
                         impl_->senderHeight,
                         impl_->senderFormat);
            return true;
        };

        while (capturing_.load(std::memory_order_acquire)) {
            const int targetFps = impl_->targetFps.load(std::memory_order_relaxed);
            const auto frameInterval = std::chrono::milliseconds(std::max(1, 1000 / targetFps));
            const auto capturePeriod = std::chrono::nanoseconds(1000000000LL / targetFps);
            const int reconnectThreshold = std::max(10, targetFps / 2);
            if (targetFps != previousFps) {
                receiveFailureCount = 0;
                nextCaptureDue = std::chrono::steady_clock::now();
                lastFreshFrame = nextCaptureDue;
                previousFps = targetFps;
                readTiming = {};
            }
            frameWaiter.waitUntil(nextCaptureDue);
            if (!capturing_.load(std::memory_order_acquire)) break;
            if (std::chrono::steady_clock::now() >= nextSenderInfoPoll) {
                nextSenderInfoPoll = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
                if (reconnectToActiveSender("Detected sender metadata change", false)) {
                    receiveFailureCount = 0;
                    lastFreshFrame = std::chrono::steady_clock::now();
                    lastSenderFrame = -1;
                    std::this_thread::sleep_for(frameInterval);
                    continue;
                }
            }

            if (impl_->senderWidth == 0 || impl_->senderHeight == 0) {
                std::this_thread::sleep_for(frameInterval);
                continue;
            }

            if (textureReady && canBuffer && !cpuShare) {
                // Prime even a buffered session with a real image. A counted
                // sender may pause indefinitely after its first picture.
                const bool buffer = !firstRead && (!directReadFits(targetFps) ||
                    std::chrono::steady_clock::now() < retryDirectAt);
                if (buffer != receiver->GetBufferMode()) {
                    receiver->SetBufferMode(buffer);
                    bufferedReads.clear();
                    slowReads = 0;
                    readTiming = {};
                    spdlog::info("[SpoutCapture] Using {} texture readback", buffer ? "buffered" : "direct");
                }
            }
            const auto readStart = std::chrono::steady_clock::now();
            // A null destination is supported for discovery. Only allow
            // writes after acknowledging the current texture's dimensions.
            const bool received = receiver->ReceiveImage(
                textureReady ? impl_->pixelBuffer.data() : nullptr, GL_BGRA, false);
            // IsUpdated is meaningful even on failure: CreateInterop can
            // fail after the SDK resized its texture for CPU fallback.
            if (receiver->IsUpdated()) {
                cpuShare = forceCpu || (!receiver->IsGLDXready() && receiver->GetAutoShare());
                textureReady = false;
                impl_->activeSenderName = receiver->GetSenderName()
                    ? receiver->GetSenderName()
                    : impl_->activeSenderName;
                getSenderMetadata(impl_->activeSenderName, advertised);
                impl_->senderWidth = receiver->GetSenderWidth();
                impl_->senderHeight = receiver->GetSenderHeight();
                impl_->senderFormat = receiver->GetSenderFormat();
                if (impl_->senderWidth == 0 || impl_->senderHeight == 0) {
                    std::this_thread::sleep_for(frameInterval);
                    continue;
                }
                impl_->pixelBuffer.assign(
                    static_cast<size_t>(impl_->senderWidth) *
                        static_cast<size_t>(impl_->senderHeight) * 4,
                    0);
                spdlog::info("[SpoutCapture] Sender updated sender='{}' {}x{} format={}",
                             impl_->activeSenderName,
                             impl_->senderWidth,
                             impl_->senderHeight,
                             impl_->senderFormat);
                textureReady = received || cpuShare;
                if (cpuShare) spdlog::info("[SpoutCapture] Using DX11 staging readback");
                firstRead = true;
                retryDirectAt = {};
                retryDelay = std::chrono::seconds(1);
                bufferedReads.clear();
                slowReads = 0;
                lastSenderFrame = -1;
                readTiming = {};
                nextCaptureDue = std::chrono::steady_clock::now();
                lastFreshFrame = nextCaptureDue;
                continue;
            }

            if (!received || !textureReady || !receiver->GetSenderWidth() || !receiver->GetSenderHeight()) {
                textureReady = false;
                receiveFailureCount++;
                if (receiveFailureCount >= reconnectThreshold) {
                    reconnectToActiveSender("Reconnected", true);
                    receiveFailureCount = 0;
                    lastFreshFrame = std::chrono::steady_clock::now();
                    lastSenderFrame = -1;
                }
                std::this_thread::sleep_for(frameInterval);
                continue;
            }
            receiveFailureCount = 0;

            const long senderFrame = receiver->GetSenderFrame();
            if (senderFrame > 0 && senderFrame == lastSenderFrame) {
                // ReceiveImage reports connection success even when no new
                // sender frame was copied. Retry promptly instead of stamping
                // old pixels as fresh and sleeping another whole frame period.
                const auto paused = std::chrono::steady_clock::now() - lastFreshFrame;
                if (paused >= std::chrono::seconds(2)) {
                    reconnectToActiveSender("Reconnected stale sender", true);
                    lastFreshFrame = std::chrono::steady_clock::now();
                    lastSenderFrame = -1;
                }
                const auto poll = std::chrono::milliseconds(paused >= std::chrono::milliseconds(250) ? 4 : 1);
                frameWaiter.waitUntil(std::chrono::steady_clock::now() + poll);
                continue;
            }
            if (senderFrame <= 0 && lastSenderFrame != senderFrame) {
                readTiming = {};
                spdlog::debug("[SpoutCapture] No frame counter, buffered={}", receiver->GetBufferMode());
            }
            lastSenderFrame = senderFrame;
            lastFreshFrame = std::chrono::steady_clock::now();
            firstRead = false;
            auto pictureTime = readStart;
            if (cpuShare || receiver->GetBufferMode()) {
                // DX11 staging alternates two textures. OpenGL maps the
                // next PBO in its configurable ring.
                // Count only new reads. Ignore unfilled (or pre-switch) slots
                // and timestamp the pixels returned, even with irregular input.
                bufferedReads.push_back(readStart);
                const size_t buffers = cpuShare ? 2u : static_cast<size_t>(std::clamp(receiver->GetBuffers(), 1, 4));
                if (bufferedReads.size() < buffers) {
                    nextCaptureDue = std::max(nextCaptureDue + capturePeriod, lastFreshFrame);
                    continue;
                }
                pictureTime = bufferedReads.front();
                bufferedReads.pop_front();
            } else if (canBuffer) {
                // A blocked texture can hold the sender as well. Switch on
                // the first multi-frame stall, but recheck a transient startup
                // stall quickly before backing off on a persistently slow GPU.
                if (lastFreshFrame - readStart > capturePeriod * 2) slowReads = 6;
                else if (lastFreshFrame - readStart > capturePeriod / 3) slowReads += 2;
                else if (slowReads) --slowReads;
                if (slowReads >= 6) {
                    // Recover from transient stalls, but back off on devices
                    // that cannot sustain direct reads at this resolution.
                    if (lastFreshFrame - retryDirectAt > std::chrono::minutes(1))
                        retryDelay = std::chrono::seconds(1);
                    retryDirectAt = lastFreshFrame + retryDelay;
                    retryDelay = std::min(retryDelay * 2, std::chrono::seconds(60));
                }
            }

            if (senderFrame <= 0 && !cpuShare && directReadFits(targetFps) && !receiver->GetBufferMode() &&
                readTiming.adjust(impl_->pixelBuffer.data(), impl_->senderWidth, impl_->senderHeight, targetFps)) {
                nextCaptureDue += std::min(capturePeriod / 8, std::chrono::nanoseconds(2000000));
                spdlog::debug("[SpoutCapture] Adjusted capture phase after repeated texture reads");
            }

            CapturedFrame frame;
            frame.width = static_cast<int>(impl_->senderWidth);
            frame.height = static_cast<int>(impl_->senderHeight);
            frame.stride = frame.width * 4;
            // A GPU readback stall is processing time, not a newer picture.
            frame.timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                pictureTime.time_since_epoch()).count() / 100;
            frame.format = CapturedFrame::Format::BGRA;
            // The SDK may leave its buffer unchanged. Keep that raw image
            // intact, including when the published copy is unpremultiplied.
            frame.data = impl_->readbackCache.take(impl_->pixelBuffer.size());
            frame.data = impl_->pixelBuffer;
            if (premultiplied) detail::unpremultiplyBgra(frame.data.data(), frame.data.size());

            if (frameCallback_) {
                frameCallback_(std::move(frame));
            }

            // Use an absolute clock: HoldFps rounds each sleep to milliseconds
            // and reanchors every iteration, allowing source/receiver drift.
            // Do not catch up with a burst after a stopped or slow sender.
            nextCaptureDue = std::max(nextCaptureDue + capturePeriod,
                                      std::chrono::steady_clock::now());
        }

        receiver->ReleaseReceiver();
        receiver->CloseOpenGL();
        receiver->Release();
        spdlog::info("[SpoutCapture] Stopped");
    });

    bool initSucceeded = false;
    {
        std::unique_lock<std::mutex> lock(impl_->initMutex);
        if (!impl_->initCV.wait_for(lock, std::chrono::seconds(5), [this]() {
                return impl_->initDone;
            })) {
            spdlog::warn("[SpoutCapture] Timed out waiting for Spout receiver initialization");
        }
        initSucceeded = impl_->initSucceeded;
    }
    if (!initSucceeded) {
        capturing_.store(false, std::memory_order_release);
        if (impl_->captureThread.joinable()) {
            impl_->captureThread.join();
        }
        return false;
    }

    return true;
#endif
}

void SpoutCapture::stopCapture() {
    const bool wasCapturing = capturing_.exchange(false, std::memory_order_acq_rel);
#if !defined(_WIN32) || !defined(VERSUS_USE_SPOUT)
    (void)wasCapturing;
    return;
#else
    if (!wasCapturing && !impl_->captureThread.joinable()) {
        return;
    }

    if (impl_->captureThread.joinable()) {
        impl_->captureThread.join();
    }
    impl_->readbackCache.reset();
    impl_->pixelBuffer.clear();
    impl_->activeSenderName.clear();
    impl_->senderWidth = 0;
    impl_->senderHeight = 0;
    impl_->senderFormat = 0;
#endif
}

bool SpoutCapture::isCapturing() const {
    return capturing_.load(std::memory_order_acquire);
}

void SpoutCapture::setFrameRate(int fps) {
#if defined(_WIN32) && defined(VERSUS_USE_SPOUT)
    // Only the capture thread calls the Spout SDK; control threads update the target.
    impl_->targetFps.store(std::clamp(fps, 1, 120), std::memory_order_relaxed);
#else
    (void)fps;
#endif
}

std::shared_ptr<const CapturedFrame> SpoutCapture::shareReadback(CapturedFrame frame) {
    return impl_->readbackCache.share(std::move(frame));
}

void SpoutCapture::setFrameCallback(FrameCallback cb) {
    frameCallback_ = std::move(cb);
}

}  // namespace versus::video

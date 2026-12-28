#include "asio_input.h"
#include "versus/audio/asio_callback_rate.h"
#include "versus/audio/audio_format_converter.h"

#include <Windows.h>
#include <objbase.h>
#include <cwASIO.h>
#include <QSettings>
#include <QUuid>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstring>
#include <future>
#include <mutex>
#include <thread>

namespace versus::audio {

void appendAsioInputs(std::vector<AudioDeviceInfo> &devices) {
    // Discovery must not open the device or load arbitrary driver DLLs.
    // Some virtual interfaces are installed for the current user only.
    for (const auto *root : {"HKEY_LOCAL_MACHINE\\SOFTWARE\\ASIO", "HKEY_CURRENT_USER\\SOFTWARE\\ASIO"}) {
        QSettings registry(root, QSettings::NativeFormat);
        for (const auto &key : registry.childGroups()) {
            const QUuid clsid(registry.value(key + "/CLSID").toString());
            if (clsid.isNull()) continue;
            AudioDeviceInfo device;
            device.id = "asio:" + clsid.toString().toStdString();
            if (std::any_of(devices.begin(), devices.end(), [&](const auto &d) { return d.id == device.id; }))
                continue;
            device.name = "ASIO - " + registry.value(key + "/Description", key).toString().toStdString();
            devices.push_back(std::move(device));
        }
    }
}

namespace {
// ASIO provides no callback context. Only one driver can own these callbacks.
// The real-time thread never waits for the UI, allocates or calls the encoder.
struct Input {
    static inline SRWLOCK lock = SRWLOCK_INIT;
    static inline Input *active = nullptr;
    unsigned capacity = 0;
    std::array<std::vector<float>, detail::MaxAsioBlocks> blocks;
    std::array<int64_t, detail::MaxAsioBlocks> firstSampleTime{};
    std::array<uint64_t, detail::MaxAsioBlocks> callbackSequence{};
    std::vector<cwASIOBufferInfo> buffers;
    std::vector<AudioSampleFormat> formats;
    std::vector<float> plane;
    std::vector<std::string> names;
    std::atomic<unsigned> read{0}, written{0};
    std::atomic<bool> invalidated{false};
    uint64_t received = 0, dropped = 0;
    long frames = 0;
    double rate = 0;
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    cwASIODriver *driver = nullptr;
    bool ownsBuffers = false, started = false;

    ~Input() {
        if (started) driver->lpVtbl->stop(driver);
        AcquireSRWLockExclusive(&lock);
        if (active == this) active = nullptr;
        ReleaseSRWLockExclusive(&lock);
        if (started) spdlog::info("[Audio] ASIO stopped: {} callbacks, {} dropped blocks", received, dropped);
        if (ownsBuffers) driver->lpVtbl->disposeBuffers(driver);
        if (driver) driver->lpVtbl->release(driver);
        if (ready) CloseHandle(ready);
    }

    void copyBlock(long index) {
        const unsigned next = written.load(std::memory_order_relaxed);
        ++received;
        if (next - read.load(std::memory_order_acquire) >= capacity) {
            ++dropped;
            return;
        }
        // Use the callback clock, so queueing behind the encoder does not
        // shift the A/V anchor. The driver's buffer contains past samples.
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        callbackSequence[next % capacity] = received;
        firstSampleTime[next % capacity] = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count() / 100
            - int64_t(frames * 10000000.0 / rate);
        auto &samples = blocks[next % capacity];
        for (size_t ch = 0; ch < buffers.size(); ++ch) {
            const auto *src = static_cast<const uint8_t *>(buffers[ch].buffers[index]);
            if (!convertInterleavedAudioToFloat(src, frames, formats[ch], plane)) return;
            for (long i = 0; i < frames; ++i) samples[i * buffers.size() + ch] = plane[i];
        }
        written.store(next + 1, std::memory_order_release);
        SetEvent(ready);
    }

    static void onBuffer(long index, cwASIOBool) {
        if (index < 0 || index > 1 || !TryAcquireSRWLockExclusive(&lock)) return;
        if (active) active->copyBlock(index);
        ReleaseSRWLockExclusive(&lock);
    }
    static void rateChanged(double rate) {
        AcquireSRWLockShared(&lock);
        if (active && rate != active->rate) {
            active->invalidated = true;
            SetEvent(active->ready);
        }
        ReleaseSRWLockShared(&lock);
    }
    static long message(long selector, long value, void *, double *) {
        if (selector == kAsioSelectorSupported)
            return value == kAsioEngineVersion || value == kAsioResetRequest || value == kAsioBufferSizeChange;
        if (selector == kAsioEngineVersion) return 2;
        if (selector == kAsioResetRequest || selector == kAsioBufferSizeChange) {
            rateChanged(0);
            return 1;
        }
        return 0;
    }
    static inline const cwASIOCallbacks callbacks{onBuffer, rateChanged, message, nullptr};

    std::string open(const CLSID &id) {
        if (!ready || FAILED(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, id,
                                              reinterpret_cast<void **>(&driver))) || !driver)
            return "ASIO driver unavailable";
        const auto *api = driver->lpVtbl;
        if (!api->init(driver, GetDesktopWindow())) return "ASIO initialization failed";
        long channels = 0, outputs = 0, minimum = 0, maximum = 0, granularity = 0;
        if (api->getChannels(driver, &channels, &outputs) != ASE_OK || channels < 1 || channels > 256 ||
            api->getBufferSize(driver, &minimum, &maximum, &frames, &granularity) != ASE_OK ||
            frames <= 0 || frames > 32768 || frames * channels > 1048576 ||
            api->getSampleRate(driver, &rate) != ASE_OK || !std::isfinite(rate) || rate < 8000 || rate > 384000)
            return "Unsupported ASIO input configuration";

        for (long i = 0; i < channels; ++i) {
            cwASIOChannelInfo info{};
            info.channel = i;
            info.isInput = ASIOTrue;
            if (api->getChannelInfo(driver, &info) != ASE_OK) return "Cannot read ASIO channel format";
            using E = AudioSampleEncoding;
            switch (info.type) {
                case ASIOSTFloat32LSB: formats.push_back({E::Float, 32, 32}); break;
                case ASIOSTInt16LSB: formats.push_back({E::PcmSigned, 16, 16}); break;
                case ASIOSTInt24LSB: formats.push_back({E::PcmSigned, 24, 24}); break;
                case ASIOSTInt32LSB: formats.push_back({E::PcmSigned, 32, 32}); break;
                default: return "Unsupported ASIO sample type. Use little-endian PCM16/24/32 or float32.";
            }
            const auto length = strnlen(info.name, sizeof(info.name));
            names.push_back(QString::fromLocal8Bit(info.name, length).simplified().toStdString());
            buffers.push_back({ASIOTrue, i, {}});
        }
        capacity = detail::asioQueueCapacity(rate, frames);
        for (unsigned i = 0; i < capacity; ++i) blocks[i].resize(frames * channels);
        plane.resize(frames);
        if (api->createBuffers(driver, buffers.data(), channels, frames, &callbacks) != ASE_OK)
            return "ASIO input buffers unavailable";
        ownsBuffers = true;
        AcquireSRWLockExclusive(&lock);
        active = this;
        ReleaseSRWLockExclusive(&lock);
        if (api->start(driver) != ASE_OK) return "ASIO driver could not start";
        started = true;
        spdlog::info("[Audio] ASIO input: {} channels at {} Hz, {} frames per buffer", channels, rate, frames);
        return {};
    }

    CaptureResult format() const {
        return {true, false, uint32_t(std::lround(rate)), uint32_t(buffers.size()), {}, names};
    }

    static void pumpMessages() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void dispatchBlock(StreamChunk &&chunk, const std::atomic<bool> &capturing,
                       const WindowAudioCaptureCore::StreamCallback &callback) {
        // Keep callback intervals below the mixer's 40 ms restart reserve,
        // leaving room for the first loopback packets and scheduling jitter.
        if (frames <= rate * .020) {
            callback(std::move(chunk));
            return;
        }

        // A long input block can span several changes of loopback activity.
        // Pace it on this worker, never in the driver callback. Use absolute
        // deadlines so delayed blocks catch up without adding another wait.
        using Clock = std::chrono::steady_clock;
        using Ticks = std::chrono::duration<int64_t, std::ratio<1, 10000000>>;
        const auto received = chunk.captureTime100ns + int64_t(frames * 10000000.0 / rate);
        const long step = std::lround(rate / 100);
        for (long offset = 0; offset < frames && capturing && !invalidated; offset += step) {
            const auto delta = int64_t(offset * 10000000.0 / rate);
            const auto due = Clock::time_point(std::chrono::duration_cast<Clock::duration>(Ticks(received + delta)));
            if (Clock::now() < due && read.load() == written.load()) {
                std::this_thread::sleep_until(due);
                pumpMessages();
                if (!capturing || invalidated) break;
            }
            const auto begin = chunk.samples.begin() + offset * chunk.channels;
            const auto end = begin + std::min(step, frames - offset) * chunk.channels;
            callback(StreamChunk{{begin, end}, chunk.sampleRate, chunk.channels,
                                 chunk.captureTime100ns + delta, offset ? 0 : chunk.droppedDuration100ns});
        }
    }

    // A driver can release a delayed batch in parts. Wait on the worker
    // only after a gap, and only extend the wait if two rapid callbacks
    // confirm a burst. Stop at the expected count or a bounded deadline.
    unsigned collectBacklog(unsigned next, unsigned expected, uint64_t sequence,
                            int64_t arrival, int64_t duration, std::chrono::steady_clock::time_point lastDelivery) {
        using namespace std::chrono;
        // Leave time for the output worker to drain before silence is final.
        const auto deadline = std::min(steady_clock::now() + milliseconds(35),
                                       lastDelivery + milliseconds(AudioSilenceWaitMs - 15));
        const auto budget = duration_cast<milliseconds>(deadline - steady_clock::now()).count();
        if (budget > 0 && next == written.load(std::memory_order_acquire))
            WaitForSingleObject(ready, static_cast<DWORD>(std::min<int64_t>(budget, 5)));
        if (next == written.load(std::memory_order_acquire) ||
            firstSampleTime[next % capacity] - arrival >= duration / 2)
            return 0;

        expected = std::min(expected, capacity - 1);
        while (written.load(std::memory_order_acquire) - next < expected && !invalidated) {
            const auto left = duration_cast<milliseconds>(deadline - steady_clock::now());
            if (left.count() <= 0) break;
            WaitForSingleObject(ready, static_cast<DWORD>(left.count()));
        }
        // Count only consecutive blocks. Normal arrivals during the wait
        // represent elapsed time, not more audio from before the gap.
        const auto available = written.load(std::memory_order_acquire) - next;
        unsigned count = 0;
        for (unsigned i = 0; i < available; ++i) {
            const auto slot = (next + i) % capacity;
            if (callbackSequence[slot] != sequence + i + 1) break;
            const auto elapsed = (firstSampleTime[slot] - arrival + duration / 2) / duration;
            if (elapsed < i + 1) count = std::max(count, i + 1 - static_cast<unsigned>(elapsed));
            if (count >= expected) return expected;
        }
        return count;
    }

    void deliver(std::atomic<bool> &capturing, const WindowAudioCaptureCore::StreamCallback &callback,
                 const InputStatusCallback &status) {
        using Clock = std::chrono::steady_clock;
        auto lastBlock = Clock::now();
        auto lastDelivery = lastBlock;
        const auto timeout = std::chrono::milliseconds(std::max(2000L, long(3000.0 * frames / rate)));
        using Rate = detail::AsioCallbackRate;
        Rate cadence(rate, frames);
        const auto duration = std::llround(frames * 10000000.0 / rate);
        detail::AsioBlockClock blockClock(duration);
        uint64_t previousSequence = 0;
        bool stalled = false;
        while (capturing && !invalidated) {
            MsgWaitForMultipleObjects(1, &ready, FALSE, 20, QS_ALLINPUT);
            pumpMessages();
            unsigned next = read.load(std::memory_order_relaxed);
            if (next != written.load(std::memory_order_acquire)) {
                lastBlock = Clock::now();
                if (stalled && status) status(InputState::Resumed, format());
                stalled = false;
            } else if (!stalled && Clock::now() - lastBlock > timeout && capturing && !invalidated) {
                stalled = true;
                cadence = Rate(rate, frames);
                if (status) status(InputState::Stalled, {});
            }
            while (capturing && !invalidated && next != written.load(std::memory_order_acquire)) {
                StreamChunk chunk{blocks[next % capacity], uint32_t(std::lround(rate)), uint32_t(buffers.size()),
                                  firstSampleTime[next % capacity]};
                const auto sequence = callbackSequence[next % capacity];
                read.store(++next, std::memory_order_release);
                if (previousSequence && sequence > previousSequence + 1) {
                    const auto missed = sequence - previousSequence - 1;
                    chunk.droppedDuration100ns = std::llround(missed * 10000000.0 * frames / rate);
                }
                previousSequence = sequence;
                // A buffer-size disagreement is diagnostic only. Never read
                // beyond the allocated block or repeatedly reset a live driver.
                const auto change = cadence.observe(sequence, chunk.captureTime100ns);
                if (change == Rate::Change::Mismatch) {
                    spdlog::warn("[Audio] ASIO measured {:.1f} callbacks/s, expected {:.1f} ({} Hz, {} frames). {}",
                                 cadence.measured(), cadence.expected(), rate, frames, AsioRateWarning);
                    if (status) status(InputState::RateMismatch, {});
                } else if (change == Rate::Change::Recovered) {
                    spdlog::info("[Audio] ASIO callback rate recovered at {:.1f} callbacks/s", cadence.measured());
                    if (status) status(InputState::RateRecovered, format());
                }
                if (chunk.droppedDuration100ns)
                    blockClock = detail::AsioBlockClock(duration);
                const auto expected = blockClock.expectedBacklog(chunk.captureTime100ns);
                const auto following = expected ? collectBacklog(next, expected, sequence,
                                                                 chunk.captureTime100ns, duration, lastDelivery) : 0;
                chunk.captureTime100ns = blockClock.capture(chunk.captureTime100ns, following);
                if (!capturing || invalidated) break;
                dispatchBlock(std::move(chunk), capturing, callback);
                lastDelivery = Clock::now();
            }
        }
        if (invalidated) spdlog::warn("[Audio] ASIO driver requested reset or changed format");
    }
};
} // namespace

CaptureResult startAsioInput(const std::string &id, WindowAudioCaptureCore::StreamCallback callback,
                             std::atomic<bool> &capturing, std::thread &worker, InputStatusCallback status) {
    std::vector<AudioDeviceInfo> inputs;
    appendAsioInputs(inputs);
    if (!callback || std::none_of(inputs.begin(), inputs.end(), [&](const auto &d) { return d.id == id; }))
        return {.error = "Selected ASIO device unavailable"};
    const CLSID clsid = QUuid(QString::fromStdString(id.substr(5)));
    std::promise<CaptureResult> started;
    auto result = started.get_future();
    capturing = true;
    worker = std::thread([clsid, &capturing, callback = std::move(callback), status = std::move(status),
                          started = std::move(started)]() mutable {
        // Serialize the entire driver lifetime. Some drivers call the host
        // during createBuffers or disposeBuffers, even outside start/stop.
        static std::mutex driverLifetime;
        std::unique_lock session(driverLifetime, std::try_to_lock);
        if (!session.owns_lock()) {
            capturing = false;
            started.set_value({.error = "An ASIO input is already open"});
            return;
        }
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(hr)) {
            capturing = false;
            started.set_value({.error = "Cannot initialize ASIO apartment"});
            return;
        }
        bool reported = false;
        try {
            // Recreate the same driver only after its old buffers, COM instance
            // and callbacks have been released on this apartment. Keep retrying
            // while selected, with a bounded, interruptible delay even if the
            // interface is missing at Go Live or keeps resetting immediately.
            unsigned retries = 0;
            bool reopening = false;
            while (capturing || !reported) {
                if (reported) {
                    if (!reopening && status) status(InputState::Reopening, {});
                    reopening = true;
                    // The old driver is already gone. Only back off if the
                    // immediate attempt failed or the device keeps resetting.
                    using namespace std::chrono;
                    const auto delay = milliseconds(retries ? (100u << (retries - 1)) : 0);
                    const auto deadline = steady_clock::now() + delay;
                    while (capturing && steady_clock::now() < deadline)
                        std::this_thread::sleep_until(std::min(deadline, steady_clock::now() + milliseconds(20)));
                    if (!capturing) break;
                    if (retries < 6) ++retries; // cap backoff at 3.2 seconds
                }
                Input input;
                const auto error = input.open(clsid);
                if (!error.empty()) {
                    if (!reported) {
                        if (!status) {
                            capturing = false;
                            started.set_value({.error = error});
                            break;
                        }
                        started.set_value({.error = error, .pending = true});
                        reported = true;
                        continue;
                    }
                    if (retries < 6)
                        spdlog::warn("[Audio] ASIO reopen attempt {} failed: {}", retries, error);
                    continue;
                }
                if (!reported) {
                    started.set_value(input.format());
                    reported = true;
                } else if (capturing && status) {
                    status(InputState::Reopened, input.format());
                }
                reopening = false;
                const auto opened = std::chrono::steady_clock::now();
                input.deliver(capturing, callback, status);
                if (!input.invalidated) break;
                if (std::chrono::steady_clock::now() - opened > std::chrono::seconds(5)) retries = 0;
            }
        } catch (const std::exception &e) {
            if (!reported) started.set_value({.error = e.what()});
            else {
                spdlog::error("[Audio] ASIO capture stopped: {}", e.what());
                if (capturing && status) {
                    try {
                        status(InputState::Failed, {});
                    } catch (...) {
                        spdlog::error("[Audio] Could not report ASIO input failure");
                    }
                }
            }
        }
        capturing = false;
        CoUninitialize();
    });
    auto opened = result.get();
    if (!opened.success && !opened.pending) worker.join();
    return opened;
}
} // namespace versus::audio

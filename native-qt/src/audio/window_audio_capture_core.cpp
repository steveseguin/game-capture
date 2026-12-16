#include "versus/audio/window_audio_capture_core.h"

#include "versus/audio/audio_format_converter.h"
#include "versus/audio/capture_trace.h"

#include <algorithm>
#include <exception>
#include <memory>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include "asio_input.h"
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <psapi.h>
#include <spdlog/spdlog.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <roapi.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

using Microsoft::WRL::ComPtr;

namespace {
constexpr DWORD kDefaultSampleRate = 48000;
constexpr WORD kDefaultChannelCount = 2;
constexpr uint32_t kMinSupportedSampleRate = 8000;
constexpr uint32_t kMaxSupportedSampleRate = 384000;
constexpr uint32_t kMaxSupportedChannelCount = 32;
constexpr REFERENCE_TIME kDefaultBufferDuration = 100000;
constexpr wchar_t kProcessLoopbackDevice[] = L"VAD\\Process_Loopback";
constexpr wchar_t kProcessLoopbackLegacyId[] = L"{B8EC8EE7-E1B3-48BB-B91C-A93EE8AC6274}";

DWORD defaultRenderSampleRate() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> client;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint)) ||
        FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                  reinterpret_cast<void **>(client.GetAddressOf())))) {
        return kDefaultSampleRate;
    }
    WAVEFORMATEX *raw = nullptr;
    const HRESULT hr = client->GetMixFormat(&raw);
    const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(raw, CoTaskMemFree);
    if (FAILED(hr) || !format) return kDefaultSampleRate;
    const DWORD rate = raw->nSamplesPerSec;
    if (rate < kMinSupportedSampleRate || rate > kMaxSupportedSampleRate) return kDefaultSampleRate;
    // The virtual process client can round fractional 10 ms buffers up on
    // every callback (221 frames at 22050 Hz), introducing periodic silent
    // input buffers. This endpoint format is only a hint: use 48 kHz when
    // the requested period cannot contain a whole number of audio frames.
    // Native endpoint/microphone formats still use the normal converter.
    if ((uint64_t(rate) * kDefaultBufferDuration) % 10000000 != 0) {
        spdlog::info("[Audio] Default render rate {} Hz has fractional capture-period frames; using {} Hz for process loopback",
                     rate, kDefaultSampleRate);
        return kDefaultSampleRate;
    }
    return rate;
}

using ActivateAudioInterfaceAsyncFn = HRESULT (WINAPI *)(LPCWSTR, REFIID, PROPVARIANT *,
    IActivateAudioInterfaceCompletionHandler *, IActivateAudioInterfaceAsyncOperation **);

ActivateAudioInterfaceAsyncFn LoadActivateAudioInterfaceAsync() {
    static ActivateAudioInterfaceAsyncFn fn = []() -> ActivateAudioInterfaceAsyncFn {
        HMODULE module = LoadLibraryW(L"Mmdevapi.dll");
        if (!module) {
            return nullptr;
        }
        return reinterpret_cast<ActivateAudioInterfaceAsyncFn>(GetProcAddress(module, "ActivateAudioInterfaceAsync"));
    }();
    return fn;
}

struct ScopedPropVariant {
    ScopedPropVariant() { PropVariantInit(&value); }
    ~ScopedPropVariant() { PropVariantClear(&value); }
    PROPVARIANT *get() { return &value; }
    PROPVARIANT value;
};

struct ScopedAudioCaptureBuffer {
    IAudioCaptureClient *client = nullptr;
    UINT32 frameCount = 0;
    bool active = false;

    ~ScopedAudioCaptureBuffer() {
        if (active && client) {
            client->ReleaseBuffer(frameCount);
        }
    }
};

struct NativeAudioFormat {
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint32_t containerBits = 0;
    uint32_t validBits = 0;
    bool floatingPoint = false;
    bool knownEncoding = false;
};

NativeAudioFormat inspectAudioFormat(const WAVEFORMATEX *format) {
    NativeAudioFormat result;
    if (!format) {
        return result;
    }

    result.sampleRate = format->nSamplesPerSec;
    result.channels = format->nChannels;
    result.containerBits = format->wBitsPerSample;
    result.validBits = format->wBitsPerSample;
    result.floatingPoint = format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    result.knownEncoding =
        format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
        format->wFormatTag == WAVE_FORMAT_PCM;

    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(format);
        result.sampleRate = ext->Format.nSamplesPerSec;
        result.channels = ext->Format.nChannels;
        result.containerBits = ext->Format.wBitsPerSample;
        result.validBits = ext->Samples.wValidBitsPerSample > 0
            ? ext->Samples.wValidBitsPerSample
            : ext->Format.wBitsPerSample;
        result.floatingPoint =
            IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        result.knownEncoding =
            result.floatingPoint ||
            IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM);
    }
    return result;
}

bool isSupportedAudioFormat(const NativeAudioFormat &format) {
    if (format.sampleRate < kMinSupportedSampleRate ||
        format.sampleRate > kMaxSupportedSampleRate) {
        return false;
    }
    if (format.channels == 0 || format.channels > kMaxSupportedChannelCount) {
        return false;
    }
    if (!format.knownEncoding) {
        return false;
    }
    return versus::audio::isSupportedAudioSampleFormat({
        format.floatingPoint
            ? versus::audio::AudioSampleEncoding::Float
            : versus::audio::AudioSampleEncoding::PcmSigned,
        static_cast<uint16_t>(format.containerBits),
        static_cast<uint16_t>(format.validBits)});
}

std::string WideToUtf8(const std::wstring &str) {
    if (str.empty()) {
        return std::string();
    }
    int required = WideCharToMultiByte(CP_UTF8, 0, str.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return std::string();
    }
    std::string utf8(static_cast<size_t>(required), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, str.c_str(), -1, &utf8[0], required, nullptr, nullptr) <= 0) {
        return std::string();
    }
    if (!utf8.empty() && utf8.back() == '\0') {
        utf8.pop_back();
    }
    return utf8;
}

std::wstring Utf8ToWide(const std::string &str) {
    if (str.empty()) {
        return std::wstring();
    }
    int required = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (required <= 0) {
        return std::wstring();
    }
    std::wstring wide(static_cast<size_t>(required), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &wide[0], required) <= 0) {
        return std::wstring();
    }
    if (!wide.empty() && wide.back() == L'\0') {
        wide.pop_back();
    }
    return wide;
}

std::string GetDeviceFriendlyName(IMMDevice *device) {
    if (!device) {
        return {};
    }

    ComPtr<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &store)) || !store) {
        return {};
    }

    ScopedPropVariant name;
    if (FAILED(store->GetValue(PKEY_Device_FriendlyName, name.get()))) {
        return {};
    }
    if (name.value.vt != VT_LPWSTR || !name.value.pwszVal) {
        return {};
    }
    return WideToUtf8(name.value.pwszVal);
}

void ReadDeviceMixFormat(IMMDevice *device, versus::audio::AudioDeviceInfo &info) {
    info.sampleRate = 0;
    info.channels = 0;
    info.bitsPerSample = 0;
    info.validBitsPerSample = 0;
    info.floatingPoint = false;
    if (!device) {
        return;
    }

    ComPtr<IAudioClient> client;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void **>(client.GetAddressOf()))) ||
        !client) {
        return;
    }

    WAVEFORMATEX *mixFormatRaw = nullptr;
    if (FAILED(client->GetMixFormat(&mixFormatRaw)) || !mixFormatRaw) {
        return;
    }
    std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> mixFormat(mixFormatRaw, CoTaskMemFree);
    const NativeAudioFormat format = inspectAudioFormat(mixFormat.get());
    info.sampleRate = format.sampleRate;
    info.channels = format.channels;
    info.bitsPerSample = format.containerBits;
    info.validBitsPerSample = format.validBits;
    info.floatingPoint = format.floatingPoint;
}

std::string GetProcessExecutableName(DWORD processId) {
    std::string result;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, processId);
    if (!process) {
        return result;
    }
    wchar_t buffer[MAX_PATH] = {0};
    DWORD size = MAX_PATH;
    if (QueryFullProcessImageNameW(process, 0, buffer, &size)) {
        std::wstring path(buffer, size);
        result = WideToUtf8(PathFindFileNameW(path.c_str()));
    }
    CloseHandle(process);
    return result;
}

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lparam) {
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    int length = GetWindowTextLengthW(hwnd);
    if (length <= 0) {
        return TRUE;
    }
    std::wstring title(static_cast<size_t>(length + 1), L'\0');
    GetWindowTextW(hwnd, &title[0], length + 1);
    title.resize(static_cast<size_t>(length));
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);

    auto windows = reinterpret_cast<std::vector<versus::audio::WindowInfo> *>(lparam);
    versus::audio::WindowInfo info;
    info.id = reinterpret_cast<uint64_t>(hwnd);
    info.processId = processId;
    info.title = WideToUtf8(title);
    info.executableName = GetProcessExecutableName(processId);
    windows->push_back(std::move(info));
    return TRUE;
}

std::vector<versus::audio::WindowInfo> EnumerateWindows() {
    std::vector<versus::audio::WindowInfo> windows;
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&windows));
    return windows;
}

std::vector<versus::audio::AudioSessionInfo> EnumerateAudioSessions() {
    std::vector<versus::audio::AudioSessionInfo> sessions;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                               IID_PPV_ARGS(&enumerator)))) {
        return sessions;
    }

    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) {
        return sessions;
    }

    ComPtr<IAudioSessionManager2> manager;
    if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void **>(manager.GetAddressOf())))) {
        return sessions;
    }

    ComPtr<IAudioSessionEnumerator> sessionEnumerator;
    if (FAILED(manager->GetSessionEnumerator(&sessionEnumerator))) {
        return sessions;
    }

    int count = 0;
    if (FAILED(sessionEnumerator->GetCount(&count))) {
        return sessions;
    }

    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> control;
        if (FAILED(sessionEnumerator->GetSession(i, &control))) {
            continue;
        }

        ComPtr<IAudioSessionControl2> control2;
        if (FAILED(control->QueryInterface(IID_PPV_ARGS(&control2)))) {
            continue;
        }

        DWORD processId = 0;
        if (FAILED(control2->GetProcessId(&processId))) {
            continue;
        }

        AudioSessionState state = AudioSessionStateInactive;
        control2->GetState(&state);

        versus::audio::AudioSessionInfo info;
        info.sessionId = static_cast<uint32_t>(i);
        info.processId = processId;
        info.active = (state == AudioSessionStateActive);
        info.executableName = GetProcessExecutableName(processId);

        LPWSTR displayName = nullptr;
        if (SUCCEEDED(control->GetDisplayName(&displayName)) && displayName) {
            info.displayName = WideToUtf8(displayName);
            CoTaskMemFree(displayName);
        }

        HRESULT systemSoundsHr = control2->IsSystemSoundsSession();
        if (SUCCEEDED(systemSoundsHr)) {
            info.isSystemSounds = (systemSoundsHr == S_OK);
        }

        sessions.push_back(std::move(info));
    }

    return sessions;
}

std::vector<versus::audio::AudioDeviceInfo> EnumerateInputDevices() {
    std::vector<versus::audio::AudioDeviceInfo> devices;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator))) ||
        !enumerator) {
        return devices;
    }

    std::string defaultDeviceId;
    ComPtr<IMMDevice> defaultDevice;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eMultimedia, &defaultDevice)) && defaultDevice) {
        LPWSTR rawDefaultId = nullptr;
        if (SUCCEEDED(defaultDevice->GetId(&rawDefaultId)) && rawDefaultId) {
            defaultDeviceId = WideToUtf8(rawDefaultId);
            CoTaskMemFree(rawDefaultId);
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
        return devices;
    }

    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return devices;
    }

    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, &device)) || !device) {
            continue;
        }

        LPWSTR rawId = nullptr;
        if (FAILED(device->GetId(&rawId)) || !rawId) {
            continue;
        }
        std::string id = WideToUtf8(rawId);
        CoTaskMemFree(rawId);
        if (id.empty()) {
            continue;
        }

        versus::audio::AudioDeviceInfo info;
        info.id = id;
        info.name = GetDeviceFriendlyName(device.Get());
        if (info.name.empty()) {
            info.name = "Microphone/input device";
        }
        info.isDefault = !defaultDeviceId.empty() && id == defaultDeviceId;
        ReadDeviceMixFormat(device.Get(), info);
        devices.push_back(std::move(info));
    }

    std::sort(devices.begin(), devices.end(), [](const auto &a, const auto &b) {
        if (a.isDefault != b.isDefault) {
            return a.isDefault;
        }
        return a.name < b.name;
    });
    return devices;
}

class ActivateAudioInterfaceHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
  public:
    ActivateAudioInterfaceHandler() { event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr); }
    ~ActivateAudioInterfaceHandler() {
        if (event_) {
            CloseHandle(event_);
        }
    }

    HRESULT GetActivateResult(IAudioClient **client, DWORD timeoutMs = 5000) {
        if (!event_) {
            return E_FAIL;
        }
        DWORD wait = WaitForSingleObject(event_, timeoutMs);
        if (wait != WAIT_OBJECT_0) {
            return HRESULT_FROM_WIN32(wait == WAIT_TIMEOUT ? WAIT_TIMEOUT : ERROR_GEN_FAILURE);
        }
        if (FAILED(result_)) {
            return result_;
        }
        if (!unknown_) {
            return E_FAIL;
        }
        return unknown_->QueryInterface(IID_PPV_ARGS(client));
    }

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation *operation) override {
        HRESULT hr = E_FAIL;
        if (operation) {
            hr = operation->GetActivateResult(&result_, &unknown_);
        }
        SetEvent(event_);
        return hr;
    }

  private:
    ComPtr<IUnknown> unknown_;
    HRESULT result_ = E_FAIL;
    HANDLE event_ = nullptr;
};

}  // namespace

namespace versus::audio {

WindowAudioCaptureCore::WindowAudioCaptureCore() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        coInitialized_ = true;
    }
    hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        roInitialized_ = true;
    }
}

WindowAudioCaptureCore::~WindowAudioCaptureCore() {
    StopCapture();
    if (roInitialized_) {
        RoUninitialize();
    }
    if (coInitialized_) {
        CoUninitialize();
    }
}

std::vector<WindowInfo> WindowAudioCaptureCore::GetWindowList() {
    return EnumerateWindows();
}

std::vector<AudioSessionInfo> WindowAudioCaptureCore::GetAudioSessions() {
    return EnumerateAudioSessions();
}

std::vector<AudioDeviceInfo> WindowAudioCaptureCore::GetInputDevices() {
    auto devices = EnumerateInputDevices();
    appendAsioInputs(devices);
    return devices;
}

CaptureResult WindowAudioCaptureCore::StartCapture(uint32_t processId) {
    StopCapture();
    return StartProcessLoopback(processId);
}

CaptureResult WindowAudioCaptureCore::StartStreamCapture(uint32_t processId, StreamCallback callback, uint32_t channels) {
    StopCapture();

    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = std::move(callback);
    }
    streaming_.store(true);

    CaptureResult result = StartProcessLoopback(processId, channels);
    if (!result.success) {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = nullptr;
        streaming_.store(false);
    }
    return result;
}

CaptureResult WindowAudioCaptureCore::StartDefaultEndpointCapture(DefaultAudioEndpoint endpoint) {
    StopCapture();
    return StartDefaultEndpoint(endpoint);
}

CaptureResult WindowAudioCaptureCore::StartDefaultEndpointStreamCapture(DefaultAudioEndpoint endpoint, StreamCallback callback) {
    StopCapture();

    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = std::move(callback);
    }
    streaming_.store(true);

    CaptureResult result = StartDefaultEndpoint(endpoint);
    if (!result.success) {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = nullptr;
        streaming_.store(false);
    }
    return result;
}

CaptureResult WindowAudioCaptureCore::StartInputDeviceStreamCapture(const std::string &deviceId, StreamCallback callback,
                                                                      InputStatusCallback status) {
    StopCapture();
    if (deviceId.starts_with("asio:")) {
        return startAsioInput(deviceId, std::move(callback), capturing_, captureThread_, std::move(status));
    }

    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = std::move(callback);
    }
    streaming_.store(true);

    CaptureResult result = StartInputDevice(deviceId);
    if (!result.success) {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = nullptr;
        streaming_.store(false);
    }
    return result;
}

void WindowAudioCaptureCore::StopCapture() {
    std::thread threadToJoin;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (capturing_.exchange(false)) {
            if (stopEvent_) {
                SetEvent(static_cast<HANDLE>(stopEvent_));
            }
            if (audioClient_ && !usingProcessLoopback_.load()) {
                static_cast<IAudioClient *>(audioClient_)->Stop();
            }
        }
        if (captureThread_.joinable()) {
            threadToJoin = std::move(captureThread_);
        }
    }

    if (threadToJoin.joinable()) {
        threadToJoin.join();
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Process loopback can invalidate an in-flight GetBuffer during
        // Stop. Let the reader release its packet and exit first.
        if (audioClient_ && usingProcessLoopback_.load()) {
            static_cast<IAudioClient *>(audioClient_)->Stop();
        }
        if (sampleReadyEvent_) {
            CloseHandle(static_cast<HANDLE>(sampleReadyEvent_));
            sampleReadyEvent_ = nullptr;
        }
        if (stopEvent_) {
            CloseHandle(static_cast<HANDLE>(stopEvent_));
            stopEvent_ = nullptr;
        }
        if (captureClient_) {
            static_cast<IAudioCaptureClient *>(captureClient_)->Release();
            captureClient_ = nullptr;
        }
        if (audioClient_) {
            static_cast<IAudioClient *>(audioClient_)->Release();
            audioClient_ = nullptr;
        }
        std::vector<float>().swap(audioBuffer_);
        usingProcessLoopback_.store(false);
        sampleRate_ = kDefaultSampleRate;
        channels_ = kDefaultChannelCount;
        bitsPerSample_ = 32;
        validBitsPerSample_ = 32;
        isFloatFormat_ = true;
        sampleFormatKnown_ = true;
    }

    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        streamCallback_ = nullptr;
        streaming_.store(false);
    }
}

std::vector<float> WindowAudioCaptureCore::DrainAudioBuffer() {
    std::vector<float> local;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!audioBuffer_.empty()) {
            local.swap(audioBuffer_);
        }
    }
    return local;
}

bool WindowAudioCaptureCore::IsCapturing() const {
    return capturing_.load();
}

CaptureResult WindowAudioCaptureCore::StartProcessLoopback(uint32_t processId, uint32_t channels) {
    CaptureResult result;

    usingProcessLoopback_.store(false);
    sampleRate_ = kDefaultSampleRate;
    channels_ = kDefaultChannelCount;
    bitsPerSample_ = 32;
    validBitsPerSample_ = 32;
    isFloatFormat_ = true;
    sampleFormatKnown_ = true;
    maxBufferSamples_ = static_cast<size_t>(kDefaultSampleRate) * kDefaultChannelCount * 15;

    ComPtr<IAudioClient> client;
    auto activateFn = LoadActivateAudioInterfaceAsync();
    if (!activateFn) {
        result.error = "ActivateAudioInterfaceAsync not available";
        return result;
    }

    AUDIOCLIENT_ACTIVATION_PARAMS activationParams = {};
    activationParams.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    activationParams.ProcessLoopbackParams.TargetProcessId = processId;
    activationParams.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    auto activateClient = [&]() -> HRESULT {
        // A failed Initialize may leave the client unusable. Each retry gets
        // its own activation/handler rather than reusing that COM object.
        client.Reset();
        ScopedPropVariant prop;
        prop.value.vt = VT_BLOB;
        prop.value.blob.cbSize = sizeof(activationParams);
        prop.value.blob.pBlobData = reinterpret_cast<BYTE *>(&activationParams);
        ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
        ComPtr<ActivateAudioInterfaceHandler> handler = Microsoft::WRL::Make<ActivateAudioInterfaceHandler>();
        HRESULT activationHr = activateFn(kProcessLoopbackDevice, __uuidof(IAudioClient), prop.get(), handler.Get(), &operation);
        if (FAILED(activationHr)) {
            activationHr = activateFn(kProcessLoopbackLegacyId, __uuidof(IAudioClient), prop.get(), handler.Get(), &operation);
        }
        if (SUCCEEDED(activationHr)) activationHr = handler->GetActivateResult(client.GetAddressOf(), 10000);
        prop.value.blob.pBlobData = nullptr;
        prop.value.blob.cbSize = 0;
        prop.value.vt = VT_EMPTY;
        return activationHr;
    };
    HRESULT hr = activateClient();
    if (FAILED(hr)) {
        result.error = "Process loopback activation failed";
        return result;
    }

    usingProcessLoopback_.store(true);

    WAVEFORMATEX *mixFormatRaw = nullptr;
    hr = client->GetMixFormat(&mixFormatRaw);
    std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> mixFormat(mixFormatRaw, CoTaskMemFree);
    WAVEFORMATEXTENSIBLE fallbackFormat = {};
    WAVEFORMATEX *format = nullptr;

    const bool usingFallbackFormat = FAILED(hr) || !mixFormat || channels == 6;
    if (usingFallbackFormat) {
        fallbackFormat.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        fallbackFormat.Format.nChannels = channels == 6 ? 6 : kDefaultChannelCount;
        // The virtual process-loopback client can leave GetMixFormat unimplemented.
        // Prefer the default render rate to avoid unnecessary conversion in
        // Windows. Process audio can span endpoints, so this is only a hint;
        // retry our established 48 kHz format if the virtual client rejects it.
        // The stateful converter normalizes captured PCM to 48 kHz afterward.
        fallbackFormat.Format.nSamplesPerSec = defaultRenderSampleRate();
        spdlog::info("[Audio] Process loopback fallback sample rate: {} Hz", fallbackFormat.Format.nSamplesPerSec);
        fallbackFormat.Format.wBitsPerSample = 32;
        fallbackFormat.Format.nBlockAlign = (fallbackFormat.Format.nChannels * fallbackFormat.Format.wBitsPerSample) / 8;
        fallbackFormat.Format.nAvgBytesPerSec = fallbackFormat.Format.nSamplesPerSec * fallbackFormat.Format.nBlockAlign;
        fallbackFormat.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        fallbackFormat.Samples.wValidBitsPerSample = fallbackFormat.Format.wBitsPerSample;
        fallbackFormat.dwChannelMask = channels == 6 ? KSAUDIO_SPEAKER_5POINT1 : KSAUDIO_SPEAKER_STEREO;
        fallbackFormat.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        format = reinterpret_cast<WAVEFORMATEX *>(&fallbackFormat);
        sampleRate_ = fallbackFormat.Format.nSamplesPerSec;
        channels_ = fallbackFormat.Format.nChannels;
        bitsPerSample_ = fallbackFormat.Format.wBitsPerSample;
        isFloatFormat_ = true;
        hr = S_OK;
    } else {
        format = mixFormat.get();
        sampleRate_ = format->nSamplesPerSec;
        channels_ = format->nChannels;
        bitsPerSample_ = format->wBitsPerSample;
        isFloatFormat_ = (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);

        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
            auto *ext = reinterpret_cast<WAVEFORMATEXTENSIBLE *>(format);
            bitsPerSample_ = ext->Format.wBitsPerSample;
            sampleRate_ = ext->Format.nSamplesPerSec;
            channels_ = ext->Format.nChannels;
            if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) {
                isFloatFormat_ = true;
            } else if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
                isFloatFormat_ = false;
            }
        }
    }

    if (!format) {
        result.error = "GetMixFormat failed";
        return result;
    }
    const NativeAudioFormat nativeFormat = inspectAudioFormat(format);
    sampleRate_ = nativeFormat.sampleRate;
    channels_ = nativeFormat.channels;
    bitsPerSample_ = nativeFormat.containerBits;
    validBitsPerSample_ = nativeFormat.validBits;
    isFloatFormat_ = nativeFormat.floatingPoint;
    sampleFormatKnown_ = nativeFormat.knownEncoding;
    if (!isSupportedAudioFormat(nativeFormat)) {
        result.error = "Unsupported audio mix format";
        spdlog::warn("[Audio] Unsupported process loopback mix format: {}Hz {}ch {}bit ({} valid), encoding={}",
                     sampleRate_,
                     channels_,
                     bitsPerSample_,
                     validBitsPerSample_,
                     sampleFormatKnown_ ? (isFloatFormat_ ? "float" : "PCM") : "unknown");
        return result;
    }

    maxBufferSamples_ = std::max<size_t>(maxBufferSamples_, static_cast<size_t>(sampleRate_) * channels_ * 4);

    auto initializeClient = [&]() {
        return client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_LOOPBACK,
            kDefaultBufferDuration, 0, format, nullptr);
    };
    hr = initializeClient();
    if (usingFallbackFormat && sampleRate_ != kDefaultSampleRate &&
        (hr == AUDCLNT_E_UNSUPPORTED_FORMAT || hr == E_INVALIDARG)) {
        spdlog::warn("[Audio] Process loopback rejected {} Hz (0x{:08X}); retrying {} Hz",
                     sampleRate_, static_cast<uint32_t>(hr), kDefaultSampleRate);
        hr = activateClient();
        if (SUCCEEDED(hr)) {
            fallbackFormat.Format.nSamplesPerSec = kDefaultSampleRate;
            fallbackFormat.Format.nAvgBytesPerSec = kDefaultSampleRate * fallbackFormat.Format.nBlockAlign;
            sampleRate_ = kDefaultSampleRate;
            hr = initializeClient();
        }
    }
    if (channels == 6 && (hr == AUDCLNT_E_UNSUPPORTED_FORMAT || hr == E_INVALIDARG)) {
        spdlog::warn("[Audio] Process loopback rejected six channels; retrying stereo at {} Hz", kDefaultSampleRate);
        hr = activateClient();
        if (SUCCEEDED(hr)) {
            fallbackFormat.Format.nChannels = kDefaultChannelCount;
            fallbackFormat.Format.nSamplesPerSec = kDefaultSampleRate;
            fallbackFormat.Format.nBlockAlign = kDefaultChannelCount * sizeof(float);
            fallbackFormat.Format.nAvgBytesPerSec = kDefaultSampleRate * fallbackFormat.Format.nBlockAlign;
            fallbackFormat.dwChannelMask = KSAUDIO_SPEAKER_STEREO;
            channels_ = kDefaultChannelCount;
            sampleRate_ = kDefaultSampleRate;
            hr = initializeClient();
        }
    }
    if (FAILED(hr)) {
        spdlog::warn("[Audio] Process loopback initialization failed at {} Hz (0x{:08X})",
                     sampleRate_, static_cast<uint32_t>(hr));
        result.error = "Process audio initialization failed at " + std::to_string(sampleRate_) + " Hz";
        return result;
    }

    sampleReadyEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stopEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!sampleReadyEvent_ || !stopEvent_) {
        result.error = "Failed to create wait events";
        return result;
    }

    hr = client->SetEventHandle(static_cast<HANDLE>(sampleReadyEvent_));
    if (FAILED(hr)) {
        result.error = "SetEventHandle failed";
        return result;
    }

    hr = client->GetService(IID_PPV_ARGS(reinterpret_cast<IAudioCaptureClient **>(&captureClient_)));
    if (FAILED(hr)) {
        result.error = "GetService(IAudioCaptureClient) failed";
        return result;
    }

    UINT32 bufferFrames = 0;
    if (SUCCEEDED(client->GetBufferSize(&bufferFrames)) && bufferFrames > 0) {
        maxBufferSamples_ = std::max<size_t>(maxBufferSamples_, static_cast<size_t>(bufferFrames) * channels_ * 4);
    }

    hr = client->Start();
    if (FAILED(hr)) {
        result.error = "IAudioClient::Start failed";
        return result;
    }

    audioClient_ = client.Detach();
    capturing_.store(true);
    captureThread_ = std::thread([this]() { CaptureLoop(); });

    result.success = true;
    result.sampleRate = sampleRate_;
    result.channels = channels_;
    result.usingProcessLoopback = usingProcessLoopback_.load();
    return result;
}

CaptureResult WindowAudioCaptureCore::StartDefaultEndpoint(DefaultAudioEndpoint endpoint) {
    CaptureResult result;

    const bool inputEndpoint = endpoint == DefaultAudioEndpoint::MultimediaInput ||
                               endpoint == DefaultAudioEndpoint::CommunicationsInput;
    const bool communicationsRole = endpoint == DefaultAudioEndpoint::CommunicationsOutput ||
                                    endpoint == DefaultAudioEndpoint::CommunicationsInput;

    usingProcessLoopback_.store(false);
    sampleRate_ = kDefaultSampleRate;
    channels_ = kDefaultChannelCount;
    bitsPerSample_ = 32;
    validBitsPerSample_ = 32;
    isFloatFormat_ = true;
    sampleFormatKnown_ = true;
    maxBufferSamples_ = static_cast<size_t>(kDefaultSampleRate) * kDefaultChannelCount * 15;

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  IID_PPV_ARGS(&enumerator));
    if (FAILED(hr)) {
        result.error = "Failed to create audio device enumerator";
        return result;
    }

    ComPtr<IMMDevice> device;
    hr = enumerator->GetDefaultAudioEndpoint(inputEndpoint ? eCapture : eRender,
                                             communicationsRole ? eCommunications : eMultimedia,
                                             &device);
    if (FAILED(hr) || !device) {
        result.error = inputEndpoint ? "Default input device unavailable" : "Default output device unavailable";
        return result;
    }

    ComPtr<IAudioClient> client;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void **>(client.GetAddressOf()));
    if (FAILED(hr) || !client) {
        result.error = "Default audio endpoint activation failed";
        return result;
    }

    WAVEFORMATEX *mixFormatRaw = nullptr;
    hr = client->GetMixFormat(&mixFormatRaw);
    std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> mixFormat(nullptr, CoTaskMemFree);
    WAVEFORMATEXTENSIBLE fallbackFormat = {};
    WAVEFORMATEX *format = nullptr;

    if (FAILED(hr) || !mixFormatRaw) {
        fallbackFormat.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        fallbackFormat.Format.nChannels = kDefaultChannelCount;
        fallbackFormat.Format.nSamplesPerSec = kDefaultSampleRate;
        fallbackFormat.Format.wBitsPerSample = 32;
        fallbackFormat.Format.nBlockAlign = (fallbackFormat.Format.nChannels * fallbackFormat.Format.wBitsPerSample) / 8;
        fallbackFormat.Format.nAvgBytesPerSec = fallbackFormat.Format.nSamplesPerSec * fallbackFormat.Format.nBlockAlign;
        fallbackFormat.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        fallbackFormat.Samples.wValidBitsPerSample = fallbackFormat.Format.wBitsPerSample;
        fallbackFormat.dwChannelMask = KSAUDIO_SPEAKER_STEREO;
        fallbackFormat.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        format = reinterpret_cast<WAVEFORMATEX *>(&fallbackFormat);
        sampleRate_ = fallbackFormat.Format.nSamplesPerSec;
        channels_ = fallbackFormat.Format.nChannels;
        bitsPerSample_ = fallbackFormat.Format.wBitsPerSample;
        isFloatFormat_ = true;
        hr = S_OK;
    } else {
        mixFormat.reset(mixFormatRaw);
        format = mixFormat.get();
        sampleRate_ = format->nSamplesPerSec;
        channels_ = format->nChannels;
        bitsPerSample_ = format->wBitsPerSample;
        isFloatFormat_ = (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);

        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
            auto *ext = reinterpret_cast<WAVEFORMATEXTENSIBLE *>(format);
            bitsPerSample_ = ext->Format.wBitsPerSample;
            sampleRate_ = ext->Format.nSamplesPerSec;
            channels_ = ext->Format.nChannels;
            if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) {
                isFloatFormat_ = true;
            } else if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
                isFloatFormat_ = false;
            }
        }
    }

    if (!format) {
        result.error = "GetMixFormat failed";
        return result;
    }
    const NativeAudioFormat nativeFormat = inspectAudioFormat(format);
    sampleRate_ = nativeFormat.sampleRate;
    channels_ = nativeFormat.channels;
    bitsPerSample_ = nativeFormat.containerBits;
    validBitsPerSample_ = nativeFormat.validBits;
    isFloatFormat_ = nativeFormat.floatingPoint;
    sampleFormatKnown_ = nativeFormat.knownEncoding;
    if (!isSupportedAudioFormat(nativeFormat)) {
        result.error = "Unsupported audio mix format";
        spdlog::warn("[Audio] Unsupported default endpoint mix format: {}Hz {}ch {}bit ({} valid), encoding={}",
                     sampleRate_,
                     channels_,
                     bitsPerSample_,
                     validBitsPerSample_,
                     sampleFormatKnown_ ? (isFloatFormat_ ? "float" : "PCM") : "unknown");
        return result;
    }

    maxBufferSamples_ = std::max<size_t>(maxBufferSamples_, static_cast<size_t>(sampleRate_) * channels_ * 4);

    DWORD streamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    if (!inputEndpoint) {
        streamFlags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    }

    hr = client->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        streamFlags,
        kDefaultBufferDuration,
        0,
        format,
        nullptr);
    if (FAILED(hr)) {
        result.error = "IAudioClient::Initialize failed";
        return result;
    }

    sampleReadyEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stopEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!sampleReadyEvent_ || !stopEvent_) {
        result.error = "Failed to create wait events";
        return result;
    }

    hr = client->SetEventHandle(static_cast<HANDLE>(sampleReadyEvent_));
    if (FAILED(hr)) {
        result.error = "SetEventHandle failed";
        return result;
    }

    hr = client->GetService(IID_PPV_ARGS(reinterpret_cast<IAudioCaptureClient **>(&captureClient_)));
    if (FAILED(hr)) {
        result.error = "GetService(IAudioCaptureClient) failed";
        return result;
    }

    UINT32 bufferFrames = 0;
    if (SUCCEEDED(client->GetBufferSize(&bufferFrames)) && bufferFrames > 0) {
        maxBufferSamples_ = std::max<size_t>(maxBufferSamples_, static_cast<size_t>(bufferFrames) * channels_ * 4);
    }

    hr = client->Start();
    if (FAILED(hr)) {
        result.error = "IAudioClient::Start failed";
        return result;
    }

    audioClient_ = client.Detach();
    capturing_.store(true);
    captureThread_ = std::thread([this]() { CaptureLoop(); });

    result.success = true;
    result.sampleRate = sampleRate_;
    result.channels = channels_;
    result.usingProcessLoopback = false;
    return result;
}

CaptureResult WindowAudioCaptureCore::StartInputDevice(const std::string &deviceId) {
    if (deviceId.empty()) {
        return StartDefaultEndpoint(DefaultAudioEndpoint::MultimediaInput);
    }

    CaptureResult result;

    usingProcessLoopback_.store(false);
    sampleRate_ = kDefaultSampleRate;
    channels_ = kDefaultChannelCount;
    bitsPerSample_ = 32;
    validBitsPerSample_ = 32;
    isFloatFormat_ = true;
    sampleFormatKnown_ = true;
    maxBufferSamples_ = static_cast<size_t>(kDefaultSampleRate) * kDefaultChannelCount * 15;

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  IID_PPV_ARGS(&enumerator));
    if (FAILED(hr) || !enumerator) {
        result.error = "Failed to create audio device enumerator";
        return result;
    }

    const std::wstring wideDeviceId = Utf8ToWide(deviceId);
    if (wideDeviceId.empty()) {
        result.error = "Selected input device id is invalid";
        return result;
    }

    ComPtr<IMMDevice> device;
    hr = enumerator->GetDevice(wideDeviceId.c_str(), &device);
    if (FAILED(hr) || !device) {
        result.error = "Selected input device unavailable";
        return result;
    }

    ComPtr<IAudioClient> client;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void **>(client.GetAddressOf()));
    if (FAILED(hr) || !client) {
        result.error = "Selected input device activation failed";
        return result;
    }

    WAVEFORMATEX *mixFormatRaw = nullptr;
    hr = client->GetMixFormat(&mixFormatRaw);
    std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> mixFormat(nullptr, CoTaskMemFree);
    WAVEFORMATEXTENSIBLE fallbackFormat = {};
    WAVEFORMATEX *format = nullptr;

    if (FAILED(hr) || !mixFormatRaw) {
        fallbackFormat.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        fallbackFormat.Format.nChannels = kDefaultChannelCount;
        fallbackFormat.Format.nSamplesPerSec = kDefaultSampleRate;
        fallbackFormat.Format.wBitsPerSample = 32;
        fallbackFormat.Format.nBlockAlign = (fallbackFormat.Format.nChannels * fallbackFormat.Format.wBitsPerSample) / 8;
        fallbackFormat.Format.nAvgBytesPerSec = fallbackFormat.Format.nSamplesPerSec * fallbackFormat.Format.nBlockAlign;
        fallbackFormat.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        fallbackFormat.Samples.wValidBitsPerSample = fallbackFormat.Format.wBitsPerSample;
        fallbackFormat.dwChannelMask = KSAUDIO_SPEAKER_STEREO;
        fallbackFormat.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        format = reinterpret_cast<WAVEFORMATEX *>(&fallbackFormat);
        sampleRate_ = fallbackFormat.Format.nSamplesPerSec;
        channels_ = fallbackFormat.Format.nChannels;
        bitsPerSample_ = fallbackFormat.Format.wBitsPerSample;
        isFloatFormat_ = true;
        hr = S_OK;
    } else {
        mixFormat.reset(mixFormatRaw);
        format = mixFormat.get();
        sampleRate_ = format->nSamplesPerSec;
        channels_ = format->nChannels;
        bitsPerSample_ = format->wBitsPerSample;
        isFloatFormat_ = (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);

        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
            auto *ext = reinterpret_cast<WAVEFORMATEXTENSIBLE *>(format);
            bitsPerSample_ = ext->Format.wBitsPerSample;
            sampleRate_ = ext->Format.nSamplesPerSec;
            channels_ = ext->Format.nChannels;
            if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) {
                isFloatFormat_ = true;
            } else if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
                isFloatFormat_ = false;
            }
        }
    }

    if (!format) {
        result.error = "GetMixFormat failed";
        return result;
    }
    const NativeAudioFormat nativeFormat = inspectAudioFormat(format);
    sampleRate_ = nativeFormat.sampleRate;
    channels_ = nativeFormat.channels;
    bitsPerSample_ = nativeFormat.containerBits;
    validBitsPerSample_ = nativeFormat.validBits;
    isFloatFormat_ = nativeFormat.floatingPoint;
    sampleFormatKnown_ = nativeFormat.knownEncoding;
    if (!isSupportedAudioFormat(nativeFormat)) {
        result.error = "Unsupported audio mix format";
        spdlog::warn("[Audio] Unsupported input device mix format: {}Hz {}ch {}bit ({} valid), encoding={}",
                     sampleRate_,
                     channels_,
                     bitsPerSample_,
                     validBitsPerSample_,
                     sampleFormatKnown_ ? (isFloatFormat_ ? "float" : "PCM") : "unknown");
        return result;
    }

    maxBufferSamples_ = std::max<size_t>(maxBufferSamples_, static_cast<size_t>(sampleRate_) * channels_ * 4);

    hr = client->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        kDefaultBufferDuration,
        0,
        format,
        nullptr);
    if (FAILED(hr)) {
        result.error = "IAudioClient::Initialize failed";
        return result;
    }

    sampleReadyEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stopEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!sampleReadyEvent_ || !stopEvent_) {
        result.error = "Failed to create wait events";
        return result;
    }

    hr = client->SetEventHandle(static_cast<HANDLE>(sampleReadyEvent_));
    if (FAILED(hr)) {
        result.error = "SetEventHandle failed";
        return result;
    }

    hr = client->GetService(IID_PPV_ARGS(reinterpret_cast<IAudioCaptureClient **>(&captureClient_)));
    if (FAILED(hr)) {
        result.error = "GetService(IAudioCaptureClient) failed";
        return result;
    }

    UINT32 bufferFrames = 0;
    if (SUCCEEDED(client->GetBufferSize(&bufferFrames)) && bufferFrames > 0) {
        maxBufferSamples_ = std::max<size_t>(maxBufferSamples_, static_cast<size_t>(bufferFrames) * channels_ * 4);
    }

    hr = client->Start();
    if (FAILED(hr)) {
        result.error = "IAudioClient::Start failed";
        return result;
    }

    audioClient_ = client.Detach();
    capturing_.store(true);
    captureThread_ = std::thread([this]() { CaptureLoop(); });

    result.success = true;
    result.sampleRate = sampleRate_;
    result.channels = channels_;
    result.usingProcessLoopback = false;
    return result;
}

void WindowAudioCaptureCore::CaptureLoop() {
    detail::CaptureTrace trace(GetCurrentThreadId());
    HANDLE waitHandles[2] = {static_cast<HANDLE>(sampleReadyEvent_), static_cast<HANDLE>(stopEvent_)};

    while (capturing_.load()) {
        DWORD wait = WaitForMultipleObjects(2, waitHandles, FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0 + 1) {
            break;
        }
        if (wait != WAIT_OBJECT_0) {
            break;
        }

        while (capturing_.load()) {
            UINT32 nextPacket = 0;
            auto *captureClient = static_cast<IAudioCaptureClient *>(captureClient_);
            HRESULT hr = captureClient->GetNextPacketSize(&nextPacket);
            if (FAILED(hr) || nextPacket == 0) {
                break;
            }

            BYTE *data = nullptr;
            UINT32 frameCount = 0;
            DWORD flags = 0;
            UINT64 captureTime100ns = 0;
            UINT64 devicePosition = 0;
            hr = captureClient->GetBuffer(&data, &frameCount, &flags, &devicePosition, &captureTime100ns);
            if (FAILED(hr)) {
                break;
            }
            ScopedAudioCaptureBuffer releaseBuffer{captureClient, frameCount, true};

            try {
                size_t sampleCount = static_cast<size_t>(frameCount) * channels_;
                std::vector<float> converted(sampleCount, 0.0f);

                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data && sampleCount > 0) {
                    const AudioSampleFormat format{
                        isFloatFormat_
                            ? AudioSampleEncoding::Float
                            : AudioSampleEncoding::PcmSigned,
                        static_cast<uint16_t>(bitsPerSample_),
                        static_cast<uint16_t>(validBitsPerSample_)};
                    if (!convertInterleavedAudioToFloat(
                            data, sampleCount, format, converted)) {
                        spdlog::warn(
                            "[Audio] Rejected capture packet format: {}bit container, {} valid, {}",
                            bitsPerSample_,
                            validBitsPerSample_,
                            isFloatFormat_ ? "float" : "PCM");
                        converted.assign(sampleCount, 0.0f);
                    }
                }

                trace.record(captureTime100ns, devicePosition, frameCount, flags, sampleRate_, channels_, converted);
                AppendSamples(converted.data(), converted.size(),
                    (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) ? 0 : static_cast<int64_t>(captureTime100ns));
            } catch (const std::exception &e) {
                spdlog::warn("[Audio] Capture packet conversion failed: {}", e.what());
            } catch (...) {
                spdlog::warn("[Audio] Capture packet conversion failed with unknown exception");
            }
        }
    }

    capturing_.store(false);
}

void WindowAudioCaptureCore::AppendSamples(const float *samples, size_t count, int64_t captureTime100ns) {
    if (!samples || count == 0) {
        return;
    }

    std::vector<float> streamCopy;
    if (streaming_.load()) {
        streamCopy.assign(samples, samples + count);
    }

    // Streaming consumers already receive every chunk. Keeping another fifteen
    // seconds wastes memory and shifts megabytes on every capture callback.
    if (!streaming_.load()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (audioBuffer_.size() + count > maxBufferSamples_) {
            size_t excess = audioBuffer_.size() + count - maxBufferSamples_;
            if (excess >= audioBuffer_.size()) {
                audioBuffer_.clear();
            } else {
                audioBuffer_.erase(audioBuffer_.begin(), audioBuffer_.begin() + excess);
            }
        }
        audioBuffer_.insert(audioBuffer_.end(), samples, samples + count);
    }

    if (!streamCopy.empty()) {
        StreamCallback callback;
        {
            std::lock_guard<std::mutex> lock(callbackMutex_);
            callback = streamCallback_;
        }
        if (callback) {
            StreamChunk chunk;
            chunk.samples = std::move(streamCopy);
            chunk.sampleRate = sampleRate_;
            chunk.channels = channels_;
            chunk.captureTime100ns = captureTime100ns;
            callback(std::move(chunk));
        }
    }
}

}  // namespace versus::audio

#else

namespace versus::audio {

WindowAudioCaptureCore::WindowAudioCaptureCore() = default;
WindowAudioCaptureCore::~WindowAudioCaptureCore() = default;

std::vector<WindowInfo> WindowAudioCaptureCore::GetWindowList() {
    return {};
}

std::vector<AudioSessionInfo> WindowAudioCaptureCore::GetAudioSessions() {
    return {};
}

std::vector<AudioDeviceInfo> WindowAudioCaptureCore::GetInputDevices() {
    return {};
}

CaptureResult WindowAudioCaptureCore::StartCapture(uint32_t) {
    return {false, false, 0, 0, "Audio capture is only supported on Windows"};
}

CaptureResult WindowAudioCaptureCore::StartStreamCapture(uint32_t, StreamCallback, uint32_t) {
    return {false, false, 0, 0, "Audio capture is only supported on Windows"};
}

CaptureResult WindowAudioCaptureCore::StartDefaultEndpointCapture(DefaultAudioEndpoint) {
    return {false, false, 0, 0, "Audio capture is only supported on Windows"};
}

CaptureResult WindowAudioCaptureCore::StartDefaultEndpointStreamCapture(DefaultAudioEndpoint, StreamCallback) {
    return {false, false, 0, 0, "Audio capture is only supported on Windows"};
}

CaptureResult WindowAudioCaptureCore::StartInputDeviceStreamCapture(const std::string &, StreamCallback, InputStatusCallback) {
    return {false, false, 0, 0, "Audio capture is only supported on Windows"};
}

void WindowAudioCaptureCore::StopCapture() {}

std::vector<float> WindowAudioCaptureCore::DrainAudioBuffer() {
    return {};
}

bool WindowAudioCaptureCore::IsCapturing() const {
    return false;
}

}  // namespace versus::audio

#endif

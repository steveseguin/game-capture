#include "versus/video/window_capture.h"
#include "versus/video/aspect_fit.h"
#include "versus/video/readback_cache.h"
#include "versus/app/frame_trace.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <chrono>
#include <future>
#include <mutex>
#include <thread>

#include <QImage>
#include <QGuiApplication>
#include <QScreen>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <windows.h>
#include <appmodel.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <Psapi.h>

#ifdef VERSUS_USE_GRAPHICS_CAPTURE
// Windows Graphics Capture API (WinRT-based)
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#pragma comment(lib, "windowsapp.lib")
using namespace winrt;
#else
// Use WRL ComPtr for static builds without WinRT
#include <wrl/client.h>
template<typename T>
using com_ptr = Microsoft::WRL::ComPtr<T>;
#endif

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#endif

namespace versus::video {

#ifdef _WIN32

namespace {

constexpr int kFramePoolBufferCount = 4;

struct ScopedOutputDuplicationFrame {
    IDXGIOutputDuplication *duplication = nullptr;
    bool active = false;

    ~ScopedOutputDuplicationFrame() {
        if (active && duplication) {
            duplication->ReleaseFrame();
        }
    }

    void dismiss() { active = false; }
};

struct ScopedD3DTextureMap {
    ID3D11DeviceContext *context = nullptr;
    ID3D11Texture2D *texture = nullptr;
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    bool active = false;

    ~ScopedD3DTextureMap() {
        if (active && context && texture) {
            context->Unmap(texture, 0);
        }
    }
};

bool tryParseWindowHandle(const std::string &windowId, HWND &outHwnd) {
    if (windowId.empty()) {
        return false;
    }

    size_t parsedChars = 0;
    unsigned long long rawValue = 0;
    try {
        rawValue = std::stoull(windowId, &parsedChars, 0);
    } catch (...) {
        return false;
    }

    if (parsedChars != windowId.size() || rawValue == 0) {
        return false;
    }

    outHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(rawValue));
    return outHwnd != nullptr;
}

struct ThumbnailPixels {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
};

struct GdiThumbnailSurface {
    HDC screen = nullptr;
    HDC memory = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    ~GdiThumbnailSurface() {
        if (previous && previous != HGDI_ERROR) { SelectObject(memory, previous); }
        if (bitmap) { DeleteObject(bitmap); }
        if (memory) { DeleteDC(memory); }
        if (screen) { ReleaseDC(nullptr, screen); }
    }
};

ThumbnailPixels captureNativeThumbnail(HWND hwnd, bool allowBitBlt = true) {
    // Get window dimensions
    RECT rect;
    if (!GetWindowRect(hwnd, &rect)) {
        return {};
    }

    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;

    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        static_cast<uint64_t>(width) * height > 32ULL * 1024 * 1024) {
        return {};
    }

    // Create compatible DC and bitmap
    GdiThumbnailSurface surface;
    surface.screen = GetDC(nullptr);
    if (!surface.screen) { return {}; }
    surface.memory = CreateCompatibleDC(surface.screen);
    surface.bitmap = CreateCompatibleBitmap(surface.screen, width, height);
    if (!surface.memory || !surface.bitmap) { return {}; }
    surface.previous = SelectObject(surface.memory, surface.bitmap);
    if (!surface.previous || surface.previous == HGDI_ERROR) { return {}; }
    HDC hdcMem = surface.memory;
    // Some applications paint only part of the supplied DC.
    PatBlt(hdcMem, 0, 0, width, height, BLACKNESS);

    // This can block indefinitely in the source process. Only call on the
    // single background worker, which owns every GDI object it passes in.
    BOOL captured = PrintWindow(hwnd, hdcMem, PW_RENDERFULLCONTENT);

    if (!captured && allowBitBlt) {
        // Fall back to BitBlt from window DC
        HDC hdcWindow = GetWindowDC(hwnd);
        if (hdcWindow) {
            captured = BitBlt(hdcMem, 0, 0, width, height, hdcWindow, 0, 0, SRCCOPY);
            ReleaseDC(hwnd, hdcWindow);
        }
    }

    if (!captured) {
        return {};
    }

    // Get bitmap bits
    BITMAPINFOHEADER bi;
    bi.biSize = sizeof(BITMAPINFOHEADER);
    bi.biWidth = width;
    bi.biHeight = -height;  // Top-down DIB
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    bi.biSizeImage = 0;
    bi.biXPelsPerMeter = 0;
    bi.biYPelsPerMeter = 0;
    bi.biClrUsed = 0;
    bi.biClrImportant = 0;

    std::vector<uint8_t> bits(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    // GetDIBits requires the bitmap to be deselected from its device context.
    SelectObject(hdcMem, surface.previous);
    surface.previous = nullptr;
    const int copiedScanlines = GetDIBits(hdcMem, surface.bitmap, 0, height, bits.data(),
                                          reinterpret_cast<BITMAPINFO *>(&bi), DIB_RGB_COLORS);

    if (copiedScanlines != height) {
        return {};
    }

    return {width, height, std::move(bits)};
}

// A hung PrintWindow must not accumulate workers on each refresh. The worker
// captures no application objects and owns its resources until Windows returns;
// shutdown does not wait on a foreign window's message loop.
std::mutex thumbnailWorkerMutex;
std::shared_future<ThumbnailPixels> thumbnailWorkerResult;

// PrintWindow executes code in another process and cannot be cancelled. Keep
// at most one compatibility request outstanding, even across stop/restart.
// The detached worker owns its GDI resources and never references a capture
// session, its callbacks, or its owner. A hung player cannot block shutdown.
std::mutex compatibilityWorkerMutex;
std::shared_future<ThumbnailPixels> compatibilityWorkerResult;

std::shared_future<ThumbnailPixels> requestCompatibilityFrame(HWND hwnd) {
    std::lock_guard<std::mutex> lock(compatibilityWorkerMutex);
    if (compatibilityWorkerResult.valid() &&
        compatibilityWorkerResult.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        return {};
    }
    auto task = std::make_shared<std::packaged_task<ThumbnailPixels()>>(
        [hwnd]() { return captureNativeThumbnail(hwnd, false); });
    compatibilityWorkerResult = task->get_future().share();
    std::thread([task]() { (*task)(); }).detach();
    return compatibilityWorkerResult;
}

bool compatibilityWindowAllowed(HWND hwnd, DWORD expectedProcess, DWORD expectedThread) {
    DWORD process = 0;
    const DWORD thread = GetWindowThreadProcessId(hwnd, &process);
    if (process != expectedProcess || thread != expectedThread ||
        !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }
    // Full-content printing of a child HWND can include its parent's pixels;
    // legacy printing avoids that but loses hardware video. Only capture the
    // selected top-level window, including after a player reparents its UI.
    const HWND root = GetAncestor(hwnd, GA_ROOT);
    if (root != hwnd) return false;
    DWORD affinity = 0;
    if (!GetWindowDisplayAffinity(hwnd, &affinity) || affinity != WDA_NONE) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(root, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return false;
    }
    return true;
}

QPixmap captureViaScreenGrab(HWND hwnd, int maxWidth, int maxHeight) {
    auto *screen = QGuiApplication::primaryScreen();
    if (!screen) {
        return QPixmap();
    }

    const WId winId = static_cast<WId>(reinterpret_cast<quintptr>(hwnd));
    QPixmap grabbed = screen->grabWindow(winId);
    if (grabbed.isNull()) {
        return QPixmap();
    }
    return grabbed.scaled(maxWidth, maxHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

#ifdef VERSUS_USE_GRAPHICS_CAPTURE

const char *appCapabilityAccessStatusToString(
    winrt::Windows::Security::Authorization::AppCapabilityAccess::AppCapabilityAccessStatus status) {
    using Status = winrt::Windows::Security::Authorization::AppCapabilityAccess::AppCapabilityAccessStatus;
    switch (status) {
        case Status::DeniedBySystem:
            return "DeniedBySystem";
        case Status::NotDeclaredByApp:
            return "NotDeclaredByApp";
        case Status::DeniedByUser:
            return "DeniedByUser";
        case Status::UserPromptRequired:
            return "UserPromptRequired";
        case Status::Allowed:
            return "Allowed";
    }
    return "Unknown";
}

bool hasPackageIdentity() {
    UINT32 packageNameLength = 0;
    return GetCurrentPackageFullName(&packageNameLength, nullptr) == ERROR_INSUFFICIENT_BUFFER;
}

#endif

}  // namespace

bool GameWindow::sameInstance(const GameWindow &other) const {
    return pid && pid == other.pid && created == other.created && id == other.id &&
        windowClass == other.windowClass && path == other.path;
}

GameWindow identifyGameWindow(const std::string &id) {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    if (!tryParseWindowHandle(id, hwnd) || !GetWindowThreadProcessId(hwnd, &pid) ||
        !pid || pid == GetCurrentProcessId() || !IsWindowVisible(hwnd) ||
        GetAncestor(hwnd, GA_ROOT) != hwnd || GetWindow(hwnd, GW_OWNER) ||
        (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return {};
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return {};
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[2048], windowClass[256];
    DWORD count = static_cast<DWORD>(std::size(path));
    FILETIME created{}, ended{}, kernel{}, user{};
    const bool ok = QueryFullProcessImageNameW(process, 0, path, &count) &&
        GetProcessTimes(process, &created, &ended, &kernel, &user);
    CloseHandle(process);
    DWORD owner = 0;
    if (!ok || !GetClassNameW(hwnd, windowClass, 256) || !GetWindowThreadProcessId(hwnd, &owner) || owner != pid) return {};
    // Several unrelated packaged apps can share this window class and
    // ApplicationFrameHost process. They cannot be tracked by executable.
    const auto slash = wcsrchr(path, L'\\');
    if (wcscmp(windowClass, L"ApplicationFrameWindow") == 0 ||
        _wcsicmp(slash ? slash + 1 : path, L"ApplicationFrameHost.exe") == 0)
        return {};
    GameWindow result{id, path, windowClass, pid,
        (uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime};
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    result.observed = (uint64_t(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    result.minimized = IsIconic(hwnd) != FALSE;
    if (!result.minimized && hwnd == GetForegroundWindow()) {
        MONITORINFO monitor{sizeof(MONITORINFO)};
        RECT client{};
        POINT origin{};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL), &monitor) &&
            GetClientRect(hwnd, &client) && ClientToScreen(hwnd, &origin)) {
            const RECT &screen = monitor.rcMonitor;
            result.fullscreen = origin.x == screen.left && origin.y == screen.top &&
                origin.x + client.right == screen.right && origin.y + client.bottom == screen.bottom;
        }
    }
    return result;
}

GameWindow GameSelection::findReplacement() const {
    // Do not request titles from our own UI thread while it may be
    // waiting for this worker to stop. No previews are needed here.
    std::vector<HWND> windows;
    EnumWindows([](HWND hwnd, LPARAM data) -> BOOL {
        DWORD pid = 0;
        RECT rect{};
        if (GetWindowThreadProcessId(hwnd, &pid) && pid != GetCurrentProcessId() &&
            IsWindowVisible(hwnd) && !IsIconic(hwnd) && GetWindowRect(hwnd, &rect) &&
            rect.right - rect.left >= 100 && rect.bottom - rect.top >= 100 && GetWindowTextLengthW(hwnd))
            reinterpret_cast<std::vector<HWND> *>(data)->push_back(hwnd);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windows));
    GameWindow match;
    for (const auto hwnd : windows) {
        const auto candidate = identifyGameWindow(std::to_string(reinterpret_cast<uintptr_t>(hwnd)));
        if (!candidate.pid || candidate.minimized || (fullscreenOnly && !candidate.fullscreen)) continue;
        if (!selected.path.empty() &&
            CompareStringOrdinal(selected.path.c_str(), -1, candidate.path.c_str(), -1, TRUE) == CSTR_EQUAL) {
            if (candidate.windowClass != selected.windowClass) continue;
            // A second, already running instance is not a restart.
            if (!candidate.sameInstance(selected) && candidate.created <= selected.observed) continue;
        } else if (std::none_of(alsoAllow.begin(), alsoAllow.end(), [&](const auto &path) {
            return CompareStringOrdinal(path.c_str(), -1, candidate.path.c_str(), -1, TRUE) == CSTR_EQUAL;
        })) continue;
        // Never guess between two instances, even with identical titles.
        if (match.pid) return {};
        match = candidate;
    }
    return match;
}

class WindowCapture::Impl {
  public:
    bool initialize() {
        D3D_FEATURE_LEVEL featureLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };

        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
        flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            featureLevels,
            ARRAYSIZE(featureLevels),
            D3D11_SDK_VERSION,
            device_.put(),
            nullptr,
            context_.put());

        if (FAILED(hr)) {
            spdlog::warn("[Capture::Impl] D3D11CreateDevice failed hr=0x{:08x}", static_cast<unsigned int>(hr));
            return false;
        }

        // Video-processor scaling keeps large window textures on the GPU until
        // they have been reduced to the configured output size. Capture still
        // works without these optional interfaces; processFrameUnsafe falls
        // back to the original full-size readback path in that case.
        hr = device_->QueryInterface(videoDevice_.put());
        if (FAILED(hr) || !videoDevice_) {
            spdlog::warn("[Capture::Impl] ID3D11VideoDevice unavailable; GPU capture scaling disabled hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
        }
        hr = context_->QueryInterface(videoContext_.put());
        if (FAILED(hr) || !videoContext_) {
            videoDevice_ = nullptr;
            spdlog::warn("[Capture::Impl] ID3D11VideoContext unavailable; GPU capture scaling disabled hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
        }

        useGraphicsCapture_ = false;
#ifdef VERSUS_USE_GRAPHICS_CAPTURE
        try {
            useGraphicsCapture_ = winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported();
        } catch (const winrt::hresult_error &e) {
            spdlog::warn("[Capture::Impl] GraphicsCapture support probe failed hr=0x{:08x} msg={}",
                         static_cast<unsigned int>(e.code()),
                         winrt::to_string(e.message()));
            useGraphicsCapture_ = false;
        } catch (const std::exception &e) {
            spdlog::warn("[Capture::Impl] GraphicsCapture support probe threw std::exception: {}", e.what());
            useGraphicsCapture_ = false;
        } catch (...) {
            spdlog::warn("[Capture::Impl] GraphicsCapture support probe failed with unknown exception");
            useGraphicsCapture_ = false;
        }
#endif
        return true;
    }

    static std::vector<WindowInfo> enumerateWindows(bool includeMinimized = false) {
        struct WindowList { std::vector<WindowInfo> windows; bool includeMinimized; };
        WindowList list{{}, includeMinimized};
        EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
            auto &items = *reinterpret_cast<WindowList *>(lParam);
            const bool minimized = IsIconic(hwnd) != FALSE;
            if (!IsWindowVisible(hwnd) || (minimized && !items.includeMinimized)) {
                return TRUE;
            }

            int titleLen = GetWindowTextLengthW(hwnd);
            if (titleLen == 0) {
                return TRUE;
            }

            std::wstring titleW(titleLen + 1, L'\0');
            GetWindowTextW(hwnd, titleW.data(), titleLen + 1);
            titleW.resize(titleLen);

            int size = WideCharToMultiByte(CP_UTF8, 0, titleW.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string title(size - 1, '\0');
            WideCharToMultiByte(CP_UTF8, 0, titleW.c_str(), -1, title.data(), size, nullptr, nullptr);

            DWORD processId = 0;
            GetWindowThreadProcessId(hwnd, &processId);

            HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
            std::string executableName;
            if (hProcess) {
                wchar_t exePath[MAX_PATH];
                DWORD pathSize = MAX_PATH;
                if (QueryFullProcessImageNameW(hProcess, 0, exePath, &pathSize)) {
                    std::wstring pathW(exePath);
                    auto pos = pathW.find_last_of(L'\\');
                    if (pos != std::wstring::npos) {
                        std::wstring nameW = pathW.substr(pos + 1);
                        int nameSize = WideCharToMultiByte(CP_UTF8, 0, nameW.c_str(), -1, nullptr, 0, nullptr, nullptr);
                        executableName.resize(nameSize - 1);
                        WideCharToMultiByte(CP_UTF8, 0, nameW.c_str(), -1, executableName.data(), nameSize, nullptr, nullptr);
                    }
                }
                CloseHandle(hProcess);
            }

            RECT rect{};
            if (minimized) {
                WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
                if (!GetWindowPlacement(hwnd, &placement)) return TRUE;
                rect = placement.rcNormalPosition;
            } else if (!GetWindowRect(hwnd, &rect)) return TRUE;
            int width = rect.right - rect.left;
            int height = rect.bottom - rect.top;
            if (width < 100 || height < 100) {
                return TRUE;
            }

            WindowInfo info;
            info.id = std::to_string(reinterpret_cast<uintptr_t>(hwnd));
            info.name = title;
            info.executableName = executableName;
            info.processId = processId;
            info.width = width;
            info.height = height;
            info.minimized = minimized;
            if (minimized && !identifyGameWindow(info.id).pid) return TRUE;
            items.windows.push_back(std::move(info));
            return TRUE;
        }, reinterpret_cast<LPARAM>(&list));
        return std::move(list.windows);
    }

    bool startCapture(HWND hwnd, int width, int height, int fps, bool preserveAlpha, bool game = false) {
        spdlog::info("[Capture::Impl] startCapture hwnd={} {}x{} @{}fps preserveAlpha={}",
                     (void*)hwnd,
                     width,
                     height,
                     fps,
                     preserveAlpha);
        if (capturing_.load(std::memory_order_acquire) || framePool_ || captureSession_ || captureThread_.joinable()) {
            spdlog::info("[Capture::Impl] Retiring previous capture session before restart");
            stopCapture();
        }
        // Retire the old worker before clearing its error/backend state.
        setLastError({});
        compatibilityCapture_.store(false, std::memory_order_release);
        targetHwnd_ = hwnd;
        targetWidth_ = width;
        targetHeight_ = height;
        targetFps_ = fps;
        requestedFps_.store(fps, std::memory_order_relaxed);
        preserveAlpha_ = preserveAlpha;
        framePacer_.reset(fps);
        framesSkippedBeforeReadback_.store(0, std::memory_order_relaxed);

        if (useGraphicsCapture_) {
            spdlog::info("[Capture::Impl] Using Windows Graphics Capture API");
            const bool started = startGraphicsCapture(hwnd);
            if (!started && compatibilityEligible_) {
                stopCapture();
                return startCompatibilityCapture(hwnd);
            }
            return started;
        }
        if (game) {
            setLastError("Game tracking requires Windows Graphics Capture.");
            return false;
        }
        spdlog::info("[Capture::Impl] Using Desktop Duplication fallback");
        return startDesktopDuplication();
    }

    void stopCapture() {
        const bool hadSession = framePool_ || captureSession_ || captureThread_.joinable();
        capturing_.store(false, std::memory_order_release);
        if (captureThread_.joinable()) {
            captureThread_.join();
        }
        // Drain resource access before Close() or releasing D3D textures.
        // The guard also outlives Impl when a queued WinRT callback arrives
        // late. Do not hold its mutex during Close(): queued callbacks must be
        // able to enter, observe the retired owner, and return.
        if (frameCallbackState_) {
            std::lock_guard<std::mutex> callbackBarrier(frameCallbackState_->mutex);
            frameCallbackState_->owner = nullptr;
        }
        frameCallbackState_.reset();
        readbackCache_.reset();
        // Retire the frame pool before releasing resources used by its callbacks.
        if (framePool_) {
            framePool_.Close();
            framePool_ = nullptr;
        }
        outputDuplication_ = nullptr;
        stagingTexture_ = nullptr;
        scaledTexture_ = nullptr;
        scaledOutputView_ = nullptr;
        videoProcessor_ = nullptr;
        videoProcessorEnumerator_ = nullptr;
        scalerSourceWidth_ = 0;
        scalerSourceHeight_ = 0;
        scalerTargetWidth_ = 0;
        scalerTargetHeight_ = 0;
        stagingWidth_ = 0;
        stagingHeight_ = 0;
        if (captureSession_) {
            captureSession_.Close();
            captureSession_ = nullptr;
        }
#ifdef VERSUS_USE_GRAPHICS_CAPTURE
        if (captureItemClosedTokenSet_ && captureItem_) {
            try {
                captureItem_.Closed(captureItemClosedToken_);
            } catch (...) {
            }
            captureItemClosedTokenSet_ = false;
        }
#endif
        captureItem_ = nullptr;
        graphicsDevice_ = nullptr;
        lastContentWidth_ = 0;
        lastContentHeight_ = 0;
        const uint64_t skipped = framesSkippedBeforeReadback_.load(std::memory_order_relaxed);
        if (hadSession && skipped > 0) {
            spdlog::info("[Capture::Impl] Skipped {} frame(s) before GPU readback", skipped);
        }
    }

    void setFrameCallback(FrameCallback callback) {
        frameCallback_ = std::move(callback);
    }

    std::shared_ptr<const CapturedFrame> shareReadback(CapturedFrame frame) {
        return readbackCache_.share(std::move(frame));
    }

    std::string lastError() const {
        std::lock_guard<std::mutex> lock(errorMutex_);
        return lastError_;
    }

    void setLastError(std::string error) {
        std::lock_guard<std::mutex> lock(errorMutex_);
        lastError_ = std::move(error);
    }

    bool usingCompatibilityCapture() const {
        return compatibilityCapture_.load(std::memory_order_acquire);
    }

    bool startCompatibilityCapture(HWND hwnd) {
        const std::string rejection = lastError();
        if (GetAncestor(hwnd, GA_ROOT) != hwnd) {
            setLastError(rejection + " Compatibility capture cannot isolate a child window. Refresh the source list and select the player's main window.");
            return false;
        }
        DWORD process = 0;
        const DWORD thread = GetWindowThreadProcessId(hwnd, &process);
        if (preserveAlpha_ || !compatibilityWindowAllowed(hwnd, process, thread)) {
            setLastError(rejection + " Compatibility capture requires a visible, unprotected window and transparency turned off.");
            return false;
        }
        try {
            auto first = requestCompatibilityFrame(hwnd);
            if (!first.valid() || first.wait_for(std::chrono::milliseconds(1000)) != std::future_status::ready) {
                setLastError(rejection + " Compatibility capture did not respond. Restore the player window and try again.");
                return false;
            }
            if (first.get().pixels.empty() || !compatibilityWindowAllowed(hwnd, process, thread)) {
                setLastError(rejection + " The player could not render a compatibility image. Try a different video renderer or the player's main window.");
                return false;
            }
            compatibilityCapture_.store(true, std::memory_order_release);
            capturing_.store(true, std::memory_order_release);
            setLastError({});
            captureThread_ = std::thread([this, hwnd, process, thread, first]() mutable {
                try {
                    auto pending = first;
                    while (capturing_.load(std::memory_order_acquire)) {
                        const auto started = std::chrono::steady_clock::now();
                        if (!compatibilityWindowAllowed(hwnd, process, thread)) break;
                        if (!pending.valid()) break;
                        while (pending.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready &&
                               capturing_.load(std::memory_order_acquire) &&
                               std::chrono::steady_clock::now() - started < std::chrono::seconds(1)) {}
                        if (!capturing_.load(std::memory_order_acquire)) return;
                        if (pending.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) break;
                        const auto &pixels = pending.get();
                        if (pixels.pixels.empty() || !compatibilityWindowAllowed(hwnd, process, thread)) break;
                        if (detail::frameAdmissionAllowed(frameAdmissionCallback_)) {
                            CapturedFrame frame;
                            frame.width = pixels.width;
                            frame.height = pixels.height;
                            frame.stride = pixels.width * 4;
                            frame.format = CapturedFrame::Format::BGRA;
                            frame.data = pixels.pixels;
                            // GDI does not provide a meaningful alpha channel.
                            for (size_t i = 3; i < frame.data.size(); i += 4) frame.data[i] = 255;
                            frame.timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()).count() / 100;
                            if (frameCallback_) frameCallback_(std::move(frame));
                        }
                        // Compatibility rendering is CPU based; cap requests at
                        // 30 FPS and never queue up work behind a slow player.
                        const auto interval = std::chrono::microseconds(
                            1000000 / std::clamp(requestedFps_.load(std::memory_order_relaxed), 1, 30));
                        while (capturing_.load(std::memory_order_acquire) &&
                               std::chrono::steady_clock::now() - started < interval) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        }
                        if (!capturing_.load(std::memory_order_acquire)) return;
                        pending = requestCompatibilityFrame(hwnd);
                    }
                    setLastError("Compatibility capture stopped: the selected window closed, became unavailable, or stopped responding. Restore the player and start again.");
                } catch (const std::exception &error) {
                    setLastError(std::string("Compatibility capture failed: ") + error.what());
                } catch (...) {
                    setLastError("Compatibility capture failed while rendering the selected window.");
                }
                spdlog::warn("[Capture::Impl] {}", lastError());
                capturing_.store(false, std::memory_order_release);
            });
            spdlog::warn("[Capture::Impl] Using PrintWindow compatibility capture after Windows Graphics Capture rejected the window; selected window only, maximum 30 FPS");
            return true;
        } catch (const std::exception &error) {
            capturing_.store(false, std::memory_order_release);
            setLastError(std::string("Compatibility capture could not start: ") + error.what());
            return false;
        }
    }

    void setFrameRate(int fps) {
        requestedFps_.store(std::clamp(fps, 1, 120), std::memory_order_relaxed);
    }

    void setFrameAdmissionCallback(FrameAdmissionCallback callback) {
        frameAdmissionCallback_ = std::move(callback);
    }

    uint64_t framesSkippedBeforeReadback() const {
        return framesSkippedBeforeReadback_.load(std::memory_order_relaxed);
    }

    bool isCapturing() const { return capturing_.load(std::memory_order_acquire); }

  private:
    detail::ReadbackCache readbackCache_;

#ifdef VERSUS_USE_GRAPHICS_CAPTURE
    void requestBorderlessCaptureAccess() {
        if (borderlessAccessRequested_) {
            return;
        }
        borderlessAccessRequested_ = true;

        if (!hasPackageIdentity()) {
            spdlog::info("[Capture::Impl] Skipping borderless access request: no package identity");
            return;
        }

        try {
            using winrt::Windows::Foundation::Metadata::ApiInformation;
            if (!ApiInformation::IsMethodPresent(L"Windows.Graphics.Capture.GraphicsCaptureAccess", L"RequestAccessAsync")) {
                spdlog::info("[Capture::Impl] Borderless capture access is unsupported on this Windows version");
                return;
            }
            using winrt::Windows::Graphics::Capture::GraphicsCaptureAccess;
            using winrt::Windows::Graphics::Capture::GraphicsCaptureAccessKind;
            const auto status = GraphicsCaptureAccess::RequestAccessAsync(GraphicsCaptureAccessKind::Borderless).get();
            spdlog::info("[Capture::Impl] Borderless capture access request completed with status={}",
                         appCapabilityAccessStatusToString(status));
        } catch (const winrt::hresult_error &e) {
            spdlog::warn("[Capture::Impl] Borderless capture access request failed hr=0x{:08x} msg={}",
                         static_cast<unsigned int>(e.code()),
                         winrt::to_string(e.message()));
        } catch (const std::exception &e) {
            spdlog::warn("[Capture::Impl] Borderless capture access request threw std::exception: {}", e.what());
        } catch (...) {
            spdlog::warn("[Capture::Impl] Borderless capture access request failed with unknown exception");
        }
    }

    void applyBorderlessCapturePreference() {
        try {
            // Windows 10 can capture windows without implementing Session3.
            // Calling the projected property directly can dereference a null
            // interface before a catch block can handle E_NOINTERFACE.
            const auto borderless = captureSession_.try_as<winrt::Windows::Graphics::Capture::IGraphicsCaptureSession3>();
            if (!borderless) {
                spdlog::info("[Capture::Impl] Borderless capture is unsupported on this Windows version");
                return;
            }
            borderless.IsBorderRequired(false);
            spdlog::info("[Capture::Impl] Requested borderless graphics capture session");
        } catch (const winrt::hresult_error &e) {
            spdlog::warn("[Capture::Impl] Failed to disable graphics capture border hr=0x{:08x} msg={}",
                         static_cast<unsigned int>(e.code()),
                         winrt::to_string(e.message()));
        } catch (const std::exception &e) {
            spdlog::warn("[Capture::Impl] Failed to disable graphics capture border: {}", e.what());
        } catch (...) {
            spdlog::warn("[Capture::Impl] Failed to disable graphics capture border with unknown exception");
        }
    }
#endif

    bool startGraphicsCapture(HWND hwnd) {
        compatibilityEligible_ = false;
        try {
            spdlog::info("[Capture::Impl] startGraphicsCapture for hwnd={}", (void*)hwnd);
            requestBorderlessCaptureAccess();
            auto interop = winrt::get_activation_factory<winrt::Windows::Graphics::Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            winrt::com_ptr<IUnknown> itemUnk;
            HRESULT hr = interop->CreateForWindow(
                hwnd,
                winrt::guid_of<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem>(),
                itemUnk.put_void());
            if (FAILED(hr)) {
                compatibilityEligible_ = hr == E_INVALIDARG;
                wchar_t className[256] = {};
                GetClassNameW(hwnd, className, 256);
                spdlog::warn("[Capture::Impl] Rejected window class={} style=0x{:08x} exStyle=0x{:08x} root={} visible={} minimized={}",
                             winrt::to_string(className), static_cast<unsigned int>(GetWindowLongW(hwnd, GWL_STYLE)),
                             static_cast<unsigned int>(GetWindowLongW(hwnd, GWL_EXSTYLE)),
                             static_cast<void *>(GetAncestor(hwnd, GA_ROOT)), IsWindowVisible(hwnd) != FALSE, IsIconic(hwnd) != FALSE);
                setLastError(fmt::format("Windows could not open the selected window for capture (0x{:08x}). Restore the player's main window, refresh the source list, and try again.", static_cast<unsigned int>(hr)));
                spdlog::error("[Capture::Impl] CreateForWindow failed with hr=0x{:08x}", (unsigned int)hr);
                return false;
            }
            spdlog::info("[Capture::Impl] CreateForWindow succeeded");

            captureItem_ = itemUnk.as<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>();
            auto callbackState = std::make_shared<FrameCallbackState>();
            callbackState->owner = this;
            frameCallbackState_ = callbackState;
            captureItemClosedToken_ = captureItem_.Closed([callbackState](auto const &, auto const &) {
                std::lock_guard<std::mutex> callbackLock(callbackState->mutex);
                if (!callbackState->owner) return;
                spdlog::warn("[Capture::Impl] Graphics capture item closed");
                callbackState->owner->capturing_.store(false, std::memory_order_release);
            });
            captureItemClosedTokenSet_ = true;

            winrt::com_ptr<IDXGIDevice> dxgiDevice;
            device_->QueryInterface(dxgiDevice.put());

            winrt::com_ptr<::IInspectable> inspectable;
            hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), inspectable.put());
            if (FAILED(hr)) {
                spdlog::error("[Capture::Impl] CreateDirect3D11DeviceFromDXGIDevice failed hr=0x{:08x}", (unsigned int)hr);
                return false;
            }

            auto d3dDevice = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
            auto size = captureItem_.Size();
            if (size.Width <= 0 || size.Height <= 0) {
                // Some Windows builds create an item with no surface for
                // unsupported child windows instead of returning E_INVALIDARG.
                compatibilityEligible_ = true;
                setLastError("Windows returned an empty capture surface for the selected window.");
                spdlog::error("[Capture::Impl] Invalid capture item size {}x{}", size.Width, size.Height);
                return false;
            }
            graphicsDevice_ = d3dDevice;
            lastContentWidth_ = size.Width;
            lastContentHeight_ = size.Height;
            spdlog::info("[Capture::Impl] Creating frame pool, size={}x{}", size.Width, size.Height);
            framePool_ = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
                d3dDevice,
                winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                kFramePoolBufferCount,
                size);

            framePool_.FrameArrived([callbackState](auto const &sender, auto const &) {
                std::lock_guard<std::mutex> callbackLock(callbackState->mutex);
                if (callbackState->owner) callbackState->owner->onFrameArrived(sender);
            });
            captureSession_ = framePool_.CreateCaptureSession(captureItem_);
            captureSession_.IsCursorCaptureEnabled(false);
            applyCaptureUpdateInterval(targetFps_);
            applyBorderlessCapturePreference();
            captureSession_.StartCapture();
            capturing_.store(true, std::memory_order_release);
            spdlog::info("[Capture::Impl] Graphics capture started successfully");
            return true;
        } catch (const winrt::hresult_error& e) {
            setLastError(fmt::format("Windows capture initialization failed (0x{:08x}): {}", static_cast<unsigned int>(e.code()), winrt::to_string(e.message())));
            spdlog::error("[Capture::Impl] WinRT exception: hr=0x{:08x} msg={}", (unsigned int)e.code(), winrt::to_string(e.message()));
            return false;
        } catch (const std::exception& e) {
            spdlog::error("[Capture::Impl] Exception: {}", e.what());
            return false;
        } catch (...) {
            spdlog::error("[Capture::Impl] Unknown exception in startGraphicsCapture");
            return false;
        }
    }

    void applyCaptureUpdateInterval(int fps) {
        // Windows 11 24H2 defaults to an OS-side 60-Hz minimum interval.
        // Compositor jitter can undershoot that rate before our own limiter
        // sees a frame. Request 1 ms and keep our readback limiter authoritative.
        // Zero/sub-millisecond values can throttle WGC on Windows 11 instead
        // of disabling throttling (Win32CaptureSample issue 82).
        // Older Windows has no session5.
        // https://github.com/robmikh/Win32CaptureSample/issues/92
        if (!captureSession_) return;
        try {
            if (auto timing = captureSession_.try_as<winrt::Windows::Graphics::Capture::IGraphicsCaptureSession5>()) {
                const auto interval = winrt::Windows::Foundation::TimeSpan{10000};
                timing.MinUpdateInterval(interval);
                spdlog::info("[Capture::Impl] OS capture update interval set to {}us for {} FPS", interval.count() / 10, fps);
            }
        } catch (const winrt::hresult_error &e) {
            spdlog::debug("[Capture::Impl] Optional capture update interval unavailable hr=0x{:08x}",
                          static_cast<unsigned int>(e.code()));
        }
    }

    bool startDesktopDuplication() {
        winrt::com_ptr<IDXGIDevice> dxgiDevice;
        HRESULT hr = device_->QueryInterface(dxgiDevice.put());
        if (FAILED(hr) || !dxgiDevice) {
            spdlog::warn("[Capture::Impl] QueryInterface(IDXGIDevice) failed hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
            return false;
        }
        winrt::com_ptr<IDXGIAdapter> adapter;
        hr = dxgiDevice->GetAdapter(adapter.put());
        if (FAILED(hr) || !adapter) {
            spdlog::warn("[Capture::Impl] IDXGIDevice::GetAdapter failed hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
            return false;
        }
        winrt::com_ptr<IDXGIOutput> output;
        hr = adapter->EnumOutputs(0, output.put());
        if (FAILED(hr) || !output) {
            spdlog::warn("[Capture::Impl] IDXGIAdapter::EnumOutputs failed hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
            return false;
        }
        DXGI_OUTPUT_DESC outputDesc = {};
        if (SUCCEEDED(output->GetDesc(&outputDesc))) {
            desktopLeft_ = outputDesc.DesktopCoordinates.left;
            desktopTop_ = outputDesc.DesktopCoordinates.top;
            desktopRight_ = outputDesc.DesktopCoordinates.right;
            desktopBottom_ = outputDesc.DesktopCoordinates.bottom;
        } else {
            desktopLeft_ = 0;
            desktopTop_ = 0;
            desktopRight_ = 0;
            desktopBottom_ = 0;
        }
        winrt::com_ptr<IDXGIOutput1> output1;
        hr = output->QueryInterface(output1.put());
        if (FAILED(hr) || !output1) {
            spdlog::warn("[Capture::Impl] QueryInterface(IDXGIOutput1) failed hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
            return false;
        }
        outputDuplication_ = nullptr;
        desktopCropWarningLogged_ = false;
        hr = output1->DuplicateOutput(device_.get(), outputDuplication_.put());
        if (FAILED(hr)) {
            spdlog::warn("[Capture::Impl] DuplicateOutput failed hr=0x{:08x}", static_cast<unsigned int>(hr));
            return false;
        }
        capturing_.store(true, std::memory_order_release);
        captureThread_ = std::thread([this]() { captureLoop(); });
        return true;
    }

    void onFrameArrived(winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const &sender) {
        try {
            onFrameArrivedUnsafe(sender);
        } catch (const winrt::hresult_error &e) {
            spdlog::warn("[Capture::Impl] Frame-arrived processing failed hr=0x{:08x} msg={}",
                         static_cast<unsigned int>(e.code()),
                         winrt::to_string(e.message()));
        } catch (const std::exception &e) {
            spdlog::warn("[Capture::Impl] Frame-arrived processing failed: {}", e.what());
        } catch (...) {
            spdlog::warn("[Capture::Impl] Frame-arrived processing failed with unknown exception");
        }
    }

    void onFrameArrivedUnsafe(winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const &sender) {
        if (!capturing_.load(std::memory_order_acquire)) {
            return;
        }
        auto frame = sender.TryGetNextFrame();
        if (!frame) {
            return;
        }
        // If callbacks coalesced during a stall, read back the newest image
        // instead of chasing old pool entries in a catch-up burst.
        for (int i = 1; i < kFramePoolBufferCount; ++i) {
            auto next = sender.TryGetNextFrame();
            if (!next) break;
            frame.Close();
            frame = std::move(next);
            framesSkippedBeforeReadback_.fetch_add(1, std::memory_order_relaxed);
        }

        const auto contentSize = frame.ContentSize();
        const int contentWidth = contentSize.Width;
        const int contentHeight = contentSize.Height;
        if (contentWidth <= 0 || contentHeight <= 0) {
            return;
        }

        if ((contentWidth != lastContentWidth_) || (contentHeight != lastContentHeight_)) {
            lastContentWidth_ = contentWidth;
            lastContentHeight_ = contentHeight;
            if (framePool_ && graphicsDevice_) {
                try {
                    framePool_.Recreate(
                        graphicsDevice_,
                        winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                        kFramePoolBufferCount,
                        contentSize);
                    spdlog::info("[Capture::Impl] Capture content resized, recreated frame pool: {}x{}",
                                 contentWidth,
                                 contentHeight);
                } catch (const winrt::hresult_error &e) {
                    spdlog::warn("[Capture::Impl] Frame pool recreate failed hr=0x{:08x} msg={}",
                                 static_cast<unsigned int>(e.code()),
                                 winrt::to_string(e.message()));
                } catch (...) {
                    spdlog::warn("[Capture::Impl] Frame pool recreate failed with unknown exception");
                }
            }
            return;
        }

        auto surface = frame.Surface();
        auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        winrt::com_ptr<ID3D11Texture2D> texture;
        const HRESULT hr = access->GetInterface(winrt::guid_of<ID3D11Texture2D>(), texture.put_void());
        if (FAILED(hr) || !texture) {
            spdlog::warn("[Capture::Impl] Failed to query capture frame texture hr=0x{:08x}",
                         static_cast<unsigned int>(hr));
            return;
        }
        int64_t timestamp = frame.SystemRelativeTime().count();
        processFrame(texture.get(), timestamp, contentWidth, contentHeight, 0, 0);
    }

    void captureLoop() {
        while (capturing_.load(std::memory_order_acquire)) {
            winrt::com_ptr<IDXGIResource> resource;
            DXGI_OUTDUPL_FRAME_INFO frameInfo;
            HRESULT hr = outputDuplication_->AcquireNextFrame(100, &frameInfo, resource.put());
            if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
                continue;
            }
            if (FAILED(hr)) {
                spdlog::warn("[Capture::Impl] Desktop duplication frame acquisition failed hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                capturing_.store(false, std::memory_order_release);
                break;
            }
            ScopedOutputDuplicationFrame releaseFrame{outputDuplication_.get(), true};
            winrt::com_ptr<ID3D11Texture2D> texture;
            hr = resource->QueryInterface(texture.put());
            if (FAILED(hr) || !texture) {
                spdlog::warn("[Capture::Impl] Desktop duplication frame was not a texture hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                continue;
            }
            D3D11_TEXTURE2D_DESC desc;
            texture->GetDesc(&desc);
            int sourceX = 0;
            int sourceY = 0;
            int contentWidth = static_cast<int>(desc.Width);
            int contentHeight = static_cast<int>(desc.Height);
            if (targetHwnd_) {
                RECT windowRect = {};
                if (!IsWindow(targetHwnd_) || !GetWindowRect(targetHwnd_, &windowRect)) {
                    spdlog::warn("[Capture::Impl] Target window closed during desktop duplication capture");
                    capturing_.store(false, std::memory_order_release);
                    break;
                }

                const LONG desktopLeft = desktopRight_ > desktopLeft_ ? desktopLeft_ : 0;
                const LONG desktopTop = desktopBottom_ > desktopTop_ ? desktopTop_ : 0;
                const LONG desktopRight = desktopRight_ > desktopLeft_ ? desktopRight_ : static_cast<LONG>(desc.Width);
                const LONG desktopBottom = desktopBottom_ > desktopTop_ ? desktopBottom_ : static_cast<LONG>(desc.Height);
                const LONG cropLeft = std::max(windowRect.left, desktopLeft);
                const LONG cropTop = std::max(windowRect.top, desktopTop);
                const LONG cropRight = std::min(windowRect.right, desktopRight);
                const LONG cropBottom = std::min(windowRect.bottom, desktopBottom);
                if (cropRight <= cropLeft || cropBottom <= cropTop) {
                    if (!desktopCropWarningLogged_) {
                        spdlog::warn("[Capture::Impl] Target window is outside duplicated output; waiting for it to return");
                        desktopCropWarningLogged_ = true;
                    }
                    continue;
                }
                desktopCropWarningLogged_ = false;
                sourceX = static_cast<int>(cropLeft - desktopLeft);
                sourceY = static_cast<int>(cropTop - desktopTop);
                contentWidth = static_cast<int>(cropRight - cropLeft);
                contentHeight = static_cast<int>(cropBottom - cropTop);
            }
            processFrame(texture.get(),
                         frameInfo.LastPresentTime.QuadPart,
                         contentWidth,
                         contentHeight,
                         sourceX,
                         sourceY);
        }
    }

    void processFrame(ID3D11Texture2D *texture,
                      int64_t timestamp,
                      int contentWidth,
                      int contentHeight,
                      int sourceX,
                      int sourceY) {
        try {
            processFrameUnsafe(texture, timestamp, contentWidth, contentHeight, sourceX, sourceY);
        } catch (const std::exception &e) {
            spdlog::warn("[Capture::Impl] Frame copy failed: {}", e.what());
        } catch (...) {
            spdlog::warn("[Capture::Impl] Frame copy failed with unknown exception");
        }
    }

    bool ensureGpuScaler(const D3D11_TEXTURE2D_DESC &sourceDesc,
                         int targetWidth,
                         int targetHeight) {
        if (!videoDevice_ || !videoContext_ ||
            targetWidth <= 0 || targetHeight <= 0 ||
            sourceDesc.Width == 0 || sourceDesc.Height == 0) {
            return false;
        }

        if (videoProcessor_ && videoProcessorEnumerator_ && scaledTexture_ && scaledOutputView_ &&
            scalerSourceWidth_ == sourceDesc.Width &&
            scalerSourceHeight_ == sourceDesc.Height &&
            scalerSourceFormat_ == sourceDesc.Format &&
            scalerTargetWidth_ == static_cast<UINT>(targetWidth) &&
            scalerTargetHeight_ == static_cast<UINT>(targetHeight)) {
            return true;
        }

        videoProcessor_ = nullptr;
        videoProcessorEnumerator_ = nullptr;
        scaledOutputView_ = nullptr;
        scaledTexture_ = nullptr;

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC contentDesc = {};
        contentDesc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        contentDesc.InputFrameRate.Numerator = static_cast<UINT>(std::max(1, targetFps_));
        contentDesc.InputFrameRate.Denominator = 1;
        contentDesc.InputWidth = sourceDesc.Width;
        contentDesc.InputHeight = sourceDesc.Height;
        contentDesc.OutputFrameRate = contentDesc.InputFrameRate;
        contentDesc.OutputWidth = static_cast<UINT>(targetWidth);
        contentDesc.OutputHeight = static_cast<UINT>(targetHeight);
        contentDesc.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;

        HRESULT hr = videoDevice_->CreateVideoProcessorEnumerator(
            &contentDesc,
            videoProcessorEnumerator_.put());
        if (FAILED(hr) || !videoProcessorEnumerator_) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] Failed to create GPU scaler enumerator hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            return false;
        }

        UINT sourceSupport = 0;
        UINT targetSupport = 0;
        hr = videoProcessorEnumerator_->CheckVideoProcessorFormat(sourceDesc.Format, &sourceSupport);
        if (FAILED(hr) || (sourceSupport & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) == 0) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] GPU scaler does not support capture format {} as input hr=0x{:08x}",
                             static_cast<unsigned int>(sourceDesc.Format),
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            videoProcessorEnumerator_ = nullptr;
            return false;
        }
        hr = videoProcessorEnumerator_->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &targetSupport);
        if (FAILED(hr) || (targetSupport & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT) == 0) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] GPU scaler does not support BGRA output hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            videoProcessorEnumerator_ = nullptr;
            return false;
        }

        hr = videoDevice_->CreateVideoProcessor(
            videoProcessorEnumerator_.get(),
            0,
            videoProcessor_.put());
        if (FAILED(hr) || !videoProcessor_) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] Failed to create GPU scaler hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            videoProcessorEnumerator_ = nullptr;
            return false;
        }

        D3D11_TEXTURE2D_DESC outputDesc = {};
        outputDesc.Width = static_cast<UINT>(targetWidth);
        outputDesc.Height = static_cast<UINT>(targetHeight);
        outputDesc.MipLevels = 1;
        outputDesc.ArraySize = 1;
        outputDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        outputDesc.SampleDesc.Count = 1;
        outputDesc.Usage = D3D11_USAGE_DEFAULT;
        outputDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
        hr = device_->CreateTexture2D(&outputDesc, nullptr, scaledTexture_.put());
        if (FAILED(hr) || !scaledTexture_) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] Failed to create GPU-scaled capture texture hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            videoProcessor_ = nullptr;
            videoProcessorEnumerator_ = nullptr;
            return false;
        }

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outputViewDesc = {};
        outputViewDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        outputViewDesc.Texture2D.MipSlice = 0;
        hr = videoDevice_->CreateVideoProcessorOutputView(
            scaledTexture_.get(),
            videoProcessorEnumerator_.get(),
            &outputViewDesc,
            scaledOutputView_.put());
        if (FAILED(hr) || !scaledOutputView_) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] Failed to create GPU scaler output view hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            scaledTexture_ = nullptr;
            videoProcessor_ = nullptr;
            videoProcessorEnumerator_ = nullptr;
            return false;
        }

        scalerSourceWidth_ = sourceDesc.Width;
        scalerSourceHeight_ = sourceDesc.Height;
        scalerSourceFormat_ = sourceDesc.Format;
        scalerTargetWidth_ = static_cast<UINT>(targetWidth);
        scalerTargetHeight_ = static_cast<UINT>(targetHeight);
        gpuScaleFailureLogged_ = false;
        spdlog::info("[Capture::Impl] GPU capture scaler ready: {}x{} -> {}x{}",
                     sourceDesc.Width,
                     sourceDesc.Height,
                     targetWidth,
                     targetHeight);
        return true;
    }

    ID3D11Texture2D *scaleFrameOnGpu(ID3D11Texture2D *texture,
                                     const D3D11_TEXTURE2D_DESC &sourceDesc,
                                     int sourceX,
                                     int sourceY,
                                     int contentWidth,
                                     int contentHeight) {
        // Video-processor drivers are optimized for opaque video and need not
        // retain the source texture's per-pixel alpha. Transparent and chroma
        // workflows keep the established alpha-preserving CPU path.
        if (preserveAlpha_) {
            return nullptr;
        }

        const int targetWidth = std::max(1, targetWidth_);
        const int targetHeight = std::max(1, targetHeight_);
        if (!ensureGpuScaler(sourceDesc, targetWidth, targetHeight)) {
            return nullptr;
        }

        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inputViewDesc = {};
        inputViewDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        inputViewDesc.Texture2D.MipSlice = 0;
        inputViewDesc.Texture2D.ArraySlice = 0;
        winrt::com_ptr<ID3D11VideoProcessorInputView> inputView;
        HRESULT hr = videoDevice_->CreateVideoProcessorInputView(
            texture,
            videoProcessorEnumerator_.get(),
            &inputViewDesc,
            inputView.put());
        if (FAILED(hr) || !inputView) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] Failed to create GPU scaler input view hr=0x{:08x}",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            return nullptr;
        }

        const RECT sourceRect = {
            sourceX,
            sourceY,
            sourceX + contentWidth,
            sourceY + contentHeight};
        const AspectFitRect fit = computeAspectFitRect(
            contentWidth,
            contentHeight,
            targetWidth,
            targetHeight);
        if (fit.width <= 0 || fit.height <= 0) {
            return nullptr;
        }
        const RECT destinationRect = {
            fit.x,
            fit.y,
            fit.x + fit.width,
            fit.y + fit.height};
        const RECT outputRect = {0, 0, targetWidth, targetHeight};
        D3D11_VIDEO_COLOR background = {};
        background.RGBA.A = 1.0f;

        videoContext_->VideoProcessorSetOutputTargetRect(videoProcessor_.get(), TRUE, &outputRect);
        videoContext_->VideoProcessorSetOutputBackgroundColor(videoProcessor_.get(), FALSE, &background);
        videoContext_->VideoProcessorSetStreamFrameFormat(
            videoProcessor_.get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        videoContext_->VideoProcessorSetStreamSourceRect(videoProcessor_.get(), 0, TRUE, &sourceRect);
        videoContext_->VideoProcessorSetStreamDestRect(videoProcessor_.get(), 0, TRUE, &destinationRect);

        D3D11_VIDEO_PROCESSOR_STREAM stream = {};
        stream.Enable = TRUE;
        stream.OutputIndex = 0;
        stream.InputFrameOrField = 0;
        stream.pInputSurface = inputView.get();
        hr = videoContext_->VideoProcessorBlt(
            videoProcessor_.get(),
            scaledOutputView_.get(),
            0,
            1,
            &stream);
        if (FAILED(hr)) {
            if (!gpuScaleFailureLogged_) {
                spdlog::warn("[Capture::Impl] GPU capture scaling failed hr=0x{:08x}; using CPU fallback",
                             static_cast<unsigned int>(hr));
                gpuScaleFailureLogged_ = true;
            }
            return nullptr;
        }
        return scaledTexture_.get();
    }

    void processFrameUnsafe(ID3D11Texture2D *texture,
                            int64_t timestamp,
                            int contentWidth,
                            int contentHeight,
                            int sourceX,
                            int sourceY) {
        if (!texture) {
            return;
        }
        std::lock_guard<std::mutex> processLock(processFrameMutex_);
        // Reset the limiter on its owning capture thread. Runtime controls must
        // not leave fresh image capture capped at the startup frame rate while
        // the output thread fills the higher requested cadence with repeats.
        const int requestedFps = requestedFps_.load(std::memory_order_relaxed);
        if (requestedFps != targetFps_) {
            targetFps_ = requestedFps;
            framePacer_.reset(targetFps_);
            applyCaptureUpdateInterval(targetFps_);
        }
        // WGC can report the same SystemRelativeTime for DIFFERENT images,
        // followed by a two-frame timestamp jump. Pixel-identity recordings
        // reproduced this on Windows 11. Pace callback arrivals instead; the
        // bounded burst allowance absorbs callback jitter without treating
        // a repeated compositor timestamp as proof of duplicate content.
        const auto frameTime = std::chrono::steady_clock::now();
        // Opt-in, timestamp-only QA evidence before admission. This separates
        // compositor delivery gaps from frames rejected by our own limiter,
        // without performing GPU readback for rejected frames.
        app::detail::FrameTrace::instance().record("capture-arrival", nullptr, timestamp);
        const bool consumerReady = detail::frameAdmissionAllowed(frameAdmissionCallback_);
        const bool paced = consumerReady && framePacer_.shouldAdmit(frameTime);
        if (!paced) {
            app::detail::FrameTrace::instance().record("capture-rejected", nullptr, timestamp);
            framesSkippedBeforeReadback_.fetch_add(1, std::memory_order_relaxed);
            if (!consumerReady || !app::detail::FrameTrace::instance().captureRejectedFrames()) return;
        }
        D3D11_TEXTURE2D_DESC desc;
        texture->GetDesc(&desc);
        if (desc.Width == 0 || desc.Height == 0) {
            return;
        }

        const int maxSourceX = std::max(0, static_cast<int>(desc.Width) - 1);
        const int maxSourceY = std::max(0, static_cast<int>(desc.Height) - 1);
        sourceX = std::clamp(sourceX, 0, maxSourceX);
        sourceY = std::clamp(sourceY, 0, maxSourceY);
        contentWidth = std::max(1, std::min<int>(contentWidth, static_cast<int>(desc.Width) - sourceX));
        contentHeight = std::max(1, std::min<int>(contentHeight, static_cast<int>(desc.Height) - sourceY));

        // A same-size BGRA image already has the encoder's capture layout.
        // Copy just its content rectangle, skipping the processor and borders.
        const bool directCopy = !preserveAlpha_ && desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM &&
            desc.SampleDesc.Count == 1 && contentWidth == targetWidth_ && contentHeight == targetHeight_;
        ID3D11Texture2D *readbackSource = directCopy ? nullptr : scaleFrameOnGpu(
            texture,
            desc,
            sourceX,
            sourceY,
            contentWidth,
            contentHeight);
        const bool gpuScaled = readbackSource != nullptr;
        if (!gpuScaled) {
            readbackSource = texture;
        }

        D3D11_TEXTURE2D_DESC readbackDesc;
        readbackSource->GetDesc(&readbackDesc);
        if (directCopy) {
            readbackDesc.Width = static_cast<UINT>(contentWidth);
            readbackDesc.Height = static_cast<UINT>(contentHeight);
        }
        if (!stagingTexture_ || stagingWidth_ != readbackDesc.Width || stagingHeight_ != readbackDesc.Height) {
            D3D11_TEXTURE2D_DESC stagingDesc = readbackDesc;
            stagingDesc.Usage = D3D11_USAGE_STAGING;
            stagingDesc.BindFlags = 0;
            stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            stagingDesc.MiscFlags = 0;
            if (FAILED(device_->CreateTexture2D(&stagingDesc, nullptr, stagingTexture_.put()))) {
                return;
            }
            stagingWidth_ = readbackDesc.Width;
            stagingHeight_ = readbackDesc.Height;
        }

        if (directCopy) {
            const D3D11_BOX area{UINT(sourceX), UINT(sourceY), 0,
                                 UINT(sourceX + contentWidth), UINT(sourceY + contentHeight), 1};
            context_->CopySubresourceRegion(stagingTexture_.get(), 0, 0, 0, 0, texture, 0, &area);
        } else {
            context_->CopyResource(stagingTexture_.get(), readbackSource);
        }
        app::detail::FrameTrace::instance().record(directCopy ? "gpu-direct" :
            gpuScaled ? "gpu-scaled" : "gpu-readback", nullptr, timestamp);
        ScopedD3DTextureMap mapped{context_.get(), stagingTexture_.get()};
        const HRESULT mapHr = context_->Map(stagingTexture_.get(), 0, D3D11_MAP_READ, 0, &mapped.mapped);
        if (FAILED(mapHr)) {
            spdlog::warn("[Capture::Impl] Failed to map staging texture hr=0x{:08x}",
                         static_cast<unsigned int>(mapHr));
            return;
        }
        mapped.active = true;

        CapturedFrame frame;
        frame.width = gpuScaled ? static_cast<int>(readbackDesc.Width) : contentWidth;
        frame.height = gpuScaled ? static_cast<int>(readbackDesc.Height) : contentHeight;
        frame.stride = frame.width * 4;
        frame.timestamp = timestamp;
        frame.format = CapturedFrame::Format::BGRA;
        const size_t rowBytes = static_cast<size_t>(frame.stride);
        const size_t dataSize = rowBytes * frame.height;
        const size_t pitch = mapped.mapped.RowPitch;
        const auto *firstRow = static_cast<const uint8_t *>(mapped.mapped.pData);
        if (!gpuScaled && !directCopy) {
            firstRow += static_cast<size_t>(sourceY) * pitch + static_cast<size_t>(sourceX) * 4;
        }
        frame.data = readbackCache_.take(dataSize);
        // Construct from the mapped rows without first clearing the entire image.
        if (pitch == rowBytes) {
            frame.data.assign(firstRow, firstRow + dataSize);
        } else {
            frame.data.reserve(dataSize);
            for (int y = 0; y < frame.height; ++y) {
                const auto *row = firstRow + static_cast<size_t>(y) * pitch;
                frame.data.insert(frame.data.end(), row, row + rowBytes);
            }
        }

        if (!paced) {
            app::detail::FrameTrace::instance().record("capture-rejected-pixels", &frame, timestamp);
            return;
        }
        if (frameCallback_) {
            frameCallback_(std::move(frame));
        }
    }

    winrt::com_ptr<ID3D11Device> device_;
    winrt::com_ptr<ID3D11DeviceContext> context_;
    winrt::com_ptr<ID3D11VideoDevice> videoDevice_;
    winrt::com_ptr<ID3D11VideoContext> videoContext_;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> videoProcessorEnumerator_;
    winrt::com_ptr<ID3D11VideoProcessor> videoProcessor_;
    winrt::com_ptr<ID3D11Texture2D> scaledTexture_;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> scaledOutputView_;
    winrt::com_ptr<ID3D11Texture2D> stagingTexture_;
    winrt::com_ptr<IDXGIOutputDuplication> outputDuplication_;

    bool useGraphicsCapture_ = false;
#ifdef VERSUS_USE_GRAPHICS_CAPTURE
    bool borderlessAccessRequested_ = false;
    winrt::event_token captureItemClosedToken_{};
    bool captureItemClosedTokenSet_ = false;
#endif
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem captureItem_{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool framePool_{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession captureSession_{nullptr};
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice graphicsDevice_{nullptr};

    HWND targetHwnd_ = nullptr;
    int targetWidth_ = 0;
    int targetHeight_ = 0;
    int targetFps_ = 60;
    std::atomic<int> requestedFps_{60};
    bool preserveAlpha_ = false;
    detail::CaptureFramePacer framePacer_{60};
    std::atomic<bool> capturing_{false};
    std::atomic<bool> compatibilityCapture_{false};
    bool compatibilityEligible_ = false;
    mutable std::mutex errorMutex_;
    std::string lastError_;
    std::atomic<uint64_t> framesSkippedBeforeReadback_{0};

    UINT stagingWidth_ = 0;
    UINT stagingHeight_ = 0;
    UINT scalerSourceWidth_ = 0;
    UINT scalerSourceHeight_ = 0;
    DXGI_FORMAT scalerSourceFormat_ = DXGI_FORMAT_UNKNOWN;
    UINT scalerTargetWidth_ = 0;
    UINT scalerTargetHeight_ = 0;
    bool gpuScaleFailureLogged_ = false;
    int lastContentWidth_ = 0;
    int lastContentHeight_ = 0;
    LONG desktopLeft_ = 0;
    LONG desktopTop_ = 0;
    LONG desktopRight_ = 0;
    LONG desktopBottom_ = 0;
    bool desktopCropWarningLogged_ = false;

    struct FrameCallbackState {
        std::mutex mutex;
        Impl *owner = nullptr;
    };
    std::shared_ptr<FrameCallbackState> frameCallbackState_;
    std::mutex processFrameMutex_;
    FrameCallback frameCallback_;
    FrameAdmissionCallback frameAdmissionCallback_;
    std::thread captureThread_;
};

#else

class WindowCapture::Impl {
  public:
    bool initialize() { return false; }
    std::vector<WindowInfo> enumerateWindows() { return {}; }
    bool startCapture(void *, int, int, int, bool) { return false; }
    void stopCapture() {}
    void setFrameCallback(FrameCallback) {}
    void setFrameAdmissionCallback(FrameAdmissionCallback) {}
    void setFrameRate(int) {}
    uint64_t framesSkippedBeforeReadback() const { return 0; }
    bool isCapturing() const { return false; }
    std::string lastError() const { return "Window capture is only available on Windows"; }
    void setLastError(std::string) {}
    bool usingCompatibilityCapture() const { return false; }
};

#endif

WindowCapture::WindowCapture() : impl_(std::make_unique<Impl>()) {
#ifdef _WIN32
    impl_->initialize();
#endif
}

WindowCapture::~WindowCapture() { stopCapture(); }

void WindowCapture::setFrameRate(int fps) {
    impl_->setFrameRate(fps);
}

std::vector<WindowInfo> WindowCapture::getWindows() {
    return impl_->enumerateWindows();
}

#ifdef _WIN32
std::vector<WindowInfo> WindowCapture::pickerWindows() {
    return Impl::enumerateWindows(true);
}

bool WindowCapture::startGame(const GameWindow &window, bool fullscreenOnly, int width, int height, int fps, bool preserveAlpha) {
    HWND hwnd = nullptr;
    const auto current = identifyGameWindow(window.id);
    if (!window.sameInstance(current) || current.minimized || (fullscreenOnly && !current.fullscreen) ||
        !tryParseWindowHandle(window.id, hwnd)) {
        impl_->setLastError("Game window changed. Select it again.");
        return false;
    }
    if (!impl_->startCapture(hwnd, width, height, fps, preserveAlpha, true)) return false;
    const auto opened = identifyGameWindow(window.id);
    if (!window.sameInstance(opened) || opened.minimized || (fullscreenOnly && !opened.fullscreen)) {
        stopCapture();
        impl_->setLastError("The game closed during startup. Select it again.");
        return false;
    }
    capturing_.store(true, std::memory_order_release);
    return true;
}
#endif

WindowInfo *WindowCapture::findWindowByName(const std::string &partialName) {
    static std::vector<WindowInfo> cached;
    cached = getWindows();
    return const_cast<WindowInfo *>(findBestWindowMatch(cached, partialName));
}

bool WindowCapture::startCapture(const std::string &windowId,
                                 int width,
                                 int height,
                                 int fps,
                                 bool preserveAlpha) {
#ifdef _WIN32
    spdlog::info("[Capture] startCapture called with windowId={}", windowId);
    HWND hwnd = nullptr;
    if (!tryParseWindowHandle(windowId, hwnd)) {
        impl_->setLastError("The selected window identifier is invalid. Refresh the source list and select the window again.");
        spdlog::warn("[Capture] Invalid windowId format: {}", windowId);
        return false;
    }
    if (!IsWindow(hwnd)) {
        impl_->setLastError("The selected window has closed or changed. Refresh the source list and select the window again.");
        spdlog::error("[Capture] Invalid window handle for windowId={}", windowId);
        return false;
    }
    spdlog::info("[Capture] Window handle valid, calling impl->startCapture");
    capturing_.store(
        impl_->startCapture(hwnd, width, height, fps, preserveAlpha),
        std::memory_order_release);
    spdlog::info("[Capture] impl->startCapture returned {}", capturing_.load(std::memory_order_acquire));
    return capturing_.load(std::memory_order_acquire);
#else
    return false;
#endif
}

void WindowCapture::stopCapture() {
    impl_->stopCapture();
    capturing_.store(false, std::memory_order_release);
}

bool WindowCapture::isCapturing() const {
    return impl_->isCapturing();
}

std::string WindowCapture::lastError() const { return impl_->lastError(); }

bool WindowCapture::usingCompatibilityCapture() const { return impl_->usingCompatibilityCapture(); }

void WindowCapture::setFrameCallback(FrameCallback cb) {
    frameCallback_ = std::move(cb);
    impl_->setFrameCallback(frameCallback_);
}

#ifdef _WIN32
std::shared_ptr<const CapturedFrame> WindowCapture::shareReadback(CapturedFrame frame) {
    return impl_->shareReadback(std::move(frame));
}
#endif

void WindowCapture::setFrameAdmissionCallback(FrameAdmissionCallback cb) {
    frameAdmissionCallback_ = std::move(cb);
    impl_->setFrameAdmissionCallback(frameAdmissionCallback_);
}

uint64_t WindowCapture::framesSkippedBeforeReadback() const {
    return impl_->framesSkippedBeforeReadback();
}

QPixmap WindowCapture::captureWindowThumbnail(const std::string &windowId, int maxWidth, int maxHeight) {
#ifdef _WIN32
    // Skip both the picker and the idle preview without changing live capture.
    static const bool disabled = QGuiApplication::arguments().contains(QStringLiteral("--no-window-previews"));
    if (disabled) return {};

    HWND hwnd = nullptr;
    if (!tryParseWindowHandle(windowId, hwnd) || !IsWindow(hwnd) || maxWidth <= 0 || maxHeight <= 0) {
        return {};
    }

    std::shared_future<ThumbnailPixels> result;
    try {
        {
            std::lock_guard<std::mutex> lock(thumbnailWorkerMutex);
            if (!thumbnailWorkerResult.valid() ||
                thumbnailWorkerResult.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
                auto task = std::make_shared<std::packaged_task<ThumbnailPixels()>>(
                    [hwnd]() { return captureNativeThumbnail(hwnd); });
                thumbnailWorkerResult = task->get_future().share();
                std::thread([task]() { (*task)(); }).detach();
                result = thumbnailWorkerResult;
            }
        }
        // While a source is stalled, use the existing non-PrintWindow fallback
        // for subsequent requests without launching another worker or waiting.
        if (result.valid() && result.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready) {
            const auto &native = result.get();
            if (!native.pixels.empty()) {
                QImage image(native.pixels.data(), native.width, native.height,
                             native.width * 4, QImage::Format_ARGB32);
                return QPixmap::fromImage(image.copy()).scaled(
                    maxWidth, maxHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
        }
    } catch (const std::exception &error) {
        spdlog::warn("[WindowCapture] Thumbnail capture failed: {}", error.what());
    }
    return captureViaScreenGrab(hwnd, maxWidth, maxHeight);
#else
    Q_UNUSED(windowId)
    Q_UNUSED(maxWidth)
    Q_UNUSED(maxHeight)
    return {};
#endif
}

}  // namespace versus::video

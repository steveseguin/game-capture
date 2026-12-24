# Game Capture

A free, open-source app for streaming games, app windows, and webcams to **VDO.Ninja and OBS**. Native Qt, hardware encoding, window audio capture, and shareable viewer links.

**Current stable releases are 0.2.70 for Windows and 0.2.69 for Apple Silicon Macs and Linux.**

## Downloads

| Platform | Download | Status |
| --- | --- | --- |
| **Windows 64-bit** | [Installer](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-setup.exe) · [Portable](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-portable.exe) · [ZIP](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-win64.zip) | Stable / production |
| **macOS — Apple Silicon** | [Download Mac ZIP](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-macos-arm64-0.2.69.zip) | Stable / production |
| **Linux — x86-64** | [Portable tar.gz](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-amd64-0.2.69-portable.tar.gz) · [Ubuntu 24.04 DEB](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-amd64-0.2.69.deb) | Stable / production |
| **Linux — ARM64** | [Portable tar.gz](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-arm64-0.2.69-portable.tar.gz) · [Ubuntu 24.04 DEB](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-arm64-0.2.69.deb) | Stable / production |

[Windows release notes](https://github.com/steveseguin/game-capture/releases/latest) · [Mac release notes](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69) · [Mac source](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-macos-arm64-0.2.69-source.tar.gz) · [Mac SHA-256](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/SHA256SUMS-macos-arm64-0.2.69.txt)

[Linux SHA-256](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/SHA256SUMS-linux-0.2.69.txt) · [Linux source](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-0.2.69-source.tar.gz) · [Dependency sources](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-0.2.69-dependencies-source.tar.gz) · [Linux release verification](docs/linux-0269-validation.md)

[![Game Capture on macOS with a demo window selected and Go Live controls](docs/macos-app-screenshot.png)](https://steveseguin.github.io/game-capture/macos-guide.html)

*Game Capture on macOS with a demo window selected.*

## Quick start

1. Download the version for your computer. On Mac, extract the ZIP and move **Game Capture.app** to Applications.
2. Open the app, select a window or camera, and choose audio if needed. Grant capture permissions when prompted.
3. Enter a stream ID or paste a VDO.Ninja URL, then click **Go Live**.
4. Share the generated viewer link or open it in OBS.

### Windows

The production version supports Windows hardware encoders, Spout2 sources, transparency in browsers and OBS, and additional output destinations including WHIP, SRT, and RTMP.

[Transparency setup with screenshots](https://steveseguin.github.io/game-capture/transparency-guide/) · [Windows setup and troubleshooting](docs/windows-guide.md)

### macOS

Apple Silicon (M-series) only, built for **macOS 14.2+**. Uses **Apple VideoToolbox** hardware H.264 or **x264** software H.264. The app is Developer ID signed and notarized. See the [Mac setup guide](https://steveseguin.github.io/game-capture/macos-guide.html) for installation, permissions, audio, and troubleshooting.

For transparent windows and Syphon sources, select H.264, choose **Browser / OBS Browser Source (H.264)** under **Alpha Playback**, enable browser alpha and share the generated link. The native OBS plugin also supports a separate alpha mask. See the [Mac release verification and timing measurements](docs/macos-0269-validation.md).

### AI assistants and automation

On Windows and Linux, an MCP client can find sources, check a stream plan before going live, and monitor or stop capture. See [MCP setup for Codex and other clients](docs/ai-control.md) or use the [local control API](docs/local-control-api.md) directly.

### Linux

Game Capture supports **x86-64** (`amd64`) and **ARM64** (`arm64`). Extract the
portable archive and run `./AppRun`, or use the DEB on Ubuntu 24.04. The archive
bundles Qt and FFmpeg. Both formats use your desktop, audio services and GPU
drivers. See the [Linux installation guide](docs/linux-install.md) and
[ARM64 build instructions](docs/linux-arm64.md).

When your desktop provides a system tray, closing the window keeps streaming. Use the tray’s **Show** action to reopen it, or **Quit** to stop and exit. On Wayland, the tray’s **Copy Share Link** action brings the window forward and completes the copy once it gains focus.

On Wayland, select **Preview window** and choose a window in the desktop permission dialog for a local video preview. Preview does not start audio capture or publishing. **Go live** uses that same capture session to start streaming; **Stop preview** releases it without going live. You can also select **Go live** directly and choose a window when prompted. The preview clears when streaming stops. Window/desktop capture hides the pointer by default; enable **Show cursor** to include it. Advanced settings also provide crop margins and optional **Remember Wayland source**. X11 also shows a selected-window thumbnail before streaming.

Keep a captured browser window visible during Wayland capture. In the owned GNOME workflow, fully covering Chrome 143 or Chromium 145 freezes the captured picture; uncovering restores it. Foreground capture passes motion, resize and restart checks, but covered-window capture remains an open parity gap.

For a VDO.Ninja room, show advanced settings and enter **Room** and **Stream password**. Use the same password in the room's director and scene pages. With H.264, **Use 640x360 for room guests/directors/viewers** keeps their previews smaller while scenes receive your configured resolution. Check **Enable director control via data channel** to allow remote changes; **Control Token** accepts an explicit token for authorized control clients. Uncheck the 640x360 option to send your configured resolution to every room role. Room settings, including this preference, persist across a clean app relaunch; capture starts only when you select a source and press **Go live**. On Wayland, enable **Remember Wayland source** to reuse the selection on desktops that support it. The desktop may ask for permission again.

While live, **Copy Link** copies the displayed viewer URL and **Open Link** opens it in your default browser. The URL includes the stream password. For a room, this link opens a solo scene at your configured resolution, matching the Windows app.

If the signaling connection drops, the app shows a reconnecting notice and retries automatically. Existing peer connections may continue carrying audio and video; new viewers must wait for signaling to reconnect. **Stop streaming** and **Quit** remain available, including while a reconnect is waiting for a server response.

For application audio, choose **Selected window/app audio**. X11 can use the selected window's process automatically; on Wayland, choose a running **Audio app** explicitly. **Refresh audio apps** updates the list after an app starts playing sound. The selection covers that process and its children, and is cleared when Game Capture is relaunched. If the app closes, select its new instance before restarting the stream. The CLI equivalent is `--audio-source=selected-window --audio-process=<PID>`; omit `--audio-process` for automatic X11 selection. System audio and microphone/input selection remain separate choices.

Application discovery includes native PipeWire playback clients as well as PulseAudio clients. Audio still requires the desktop's PulseAudio service or PipeWire's PulseAudio compatibility service. JACK DSP clients are not yet available for individual application capture; their output can be captured with **System audio (all apps)** when routed through PipeWire to that output. If a native client goes silent after an output change, check playback at the new destination and try **Reconnect selected audio**. See the [audio investigation](docs/linux-0269-validation.md#audio-investigation).

**Camera / Webcam** accepts supported V4L2 raw YUV/RGB and MJPEG devices, including virtual V4L2 cameras. The Facecam's MJPEG path, Cam Link's NV12 path and an owned `v4l2loopback` input have bounded packaged workflow coverage. This does not qualify every camera format, physical hot-plug, OBS itself or camera motion fidelity. Camera mode uses **Camera Resolution** for the encoded output as well as the requested capture size.

For voice-chat output, choose **Communications output (selected device)** and select the output used by your voice-chat app. Configure that app to play through the same output; Game Capture shares all sound on that output. The choice is saved. If the output disappears, its capture stops without switching devices; refresh the output list and restart streaming to capture it again. The CLI equivalent is `--audio-source=communications-output --communications-output-device=pulse-output:<sink-name>`; `pactl list short sinks` lists output names. This explicit Linux selection replaces the Windows communications-device role.

Audio capture failures remain visible above the settings while video continues. Reconnect the affected device, then use **Reconnect selected audio** to reopen the configured inputs while video stays live. Stop to select a replacement device. Primary audio and microphone failures are reported separately; stopping clears the notice, and a new attempt reports any remaining problem.

For software video, leave **FFmpeg Path** and **FFmpeg Options** empty to use the native Linux encoder. VP9 and AV1 also support an external FFmpeg helper: enter a path, custom options, or both. Options alone use the distribution FFmpeg (`/usr/bin/ffmpeg` when installed). Explicit paths and environment overrides take precedence over that default. The CLI equivalents are `--ffmpeg-path=/path/to/ffmpeg` and `--ffmpeg-options="-threads 2"`. H.264 and HEVC use the native encoder; HEVC receiver compatibility is still unqualified.

Saved output destinations use your desktop's Secret Service password store, such as GNOME Keyring. Keep its default collection unlocked while editing destinations. URLs and credentials are stored together there; the settings file holds only a reference. If storage fails, a message appears beside the output settings and those changes remain session-only. Repair or unlock the store and restart Game Capture to restore saved profiles. **File → Reset to Defaults** also removes the saved destination entry. Linux builds require `libsecret-1-dev`, `libxcb-damage0-dev`, `libxcb-xfixes0-dev` and `libxcb-randr0-dev` in addition to the media dependencies.

Linux installation, upgrades, capture controls and encoder requirements: [Linux guide](docs/linux-install.md).

## Help and development

- [Website](https://steveseguin.github.io/game-capture/gamecapture.html) · [Screenshots & demos](media-assets/README.md) · [Setup guide](https://docs.vdo.ninja/guides/using-game-capture-with-vdo.ninja)
- [Report an issue](https://github.com/steveseguin/game-capture/issues) — include your OS, source, encoder, and logs from **Help → Open Log Folder**. Remove credentials before sharing logs.
- [Build & validation guide](docs/developer-guide.md) · [Release playbook](docs/RELEASES.md) · [Local security guards](docs/development-security.md)
- [Contributing](CONTRIBUTING.md) — requires a signed [Contributor License Agreement](CLA.md), permitting Steve Seguin to relicense contributions under MIT, other open-source licenses, or proprietary terms.

Free and open source under [AGPL-3.0](LICENSE).

Encoding: **[Illustrated settings guide: resolution, bitrate, WHIP and CPU/GPU costs](https://steveseguin.github.io/game-capture/encoder-guide/)** · [Default policy](docs/streaming-defaults.md).

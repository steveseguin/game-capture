# Game Capture

A free, open-source app for streaming games, app windows, and webcams to **VDO.Ninja and OBS**. Native Qt, hardware encoding, window audio capture, and shareable viewer links.

**Game Capture 0.2.69 is available for Windows and Apple Silicon Macs.**

## Downloads

| Platform | Download | Status |
| --- | --- | --- |
| **Windows 64-bit** | [Installer](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-setup.exe) · [Portable](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-portable.exe) · [ZIP](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-win64.zip) | Stable / production |
| **macOS — Apple Silicon** | [Download Mac ZIP](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-macos-arm64-0.2.69.zip) | Stable / production |

[Windows release notes](https://github.com/steveseguin/game-capture/releases/latest) · [Mac release notes](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69) · [Mac source](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-macos-arm64-0.2.69-source.tar.gz) · [Mac SHA-256](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/SHA256SUMS-macos-arm64-0.2.69.txt)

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

On Windows, an MCP client can find sources, check a stream plan before going live, and monitor or stop capture. See [MCP setup for Codex and other clients](docs/ai-control.md) or use the [local control API](docs/local-control-api.md) directly.

## Help and development

- [Website](https://steveseguin.github.io/game-capture/gamecapture.html) · [Screenshots & demos](media-assets/README.md) · [Setup guide](https://docs.vdo.ninja/guides/using-game-capture-with-vdo.ninja)
- [Report an issue](https://github.com/steveseguin/game-capture/issues) — include your OS, source, encoder, and logs from **Help → Open Log Folder**. Remove credentials before sharing logs.
- [Build & validation guide](docs/developer-guide.md) · [Release playbook](docs/RELEASES.md) · [Local security guards](docs/development-security.md)
- [Contributing](CONTRIBUTING.md) — requires a signed [Contributor License Agreement](CLA.md), permitting Steve Seguin to relicense contributions under MIT, other open-source licenses, or proprietary terms.

Free and open source under [AGPL-3.0](LICENSE).

Encoding: **[Illustrated settings guide: resolution, bitrate, WHIP and CPU/GPU costs](https://steveseguin.github.io/game-capture/encoder-guide/)** · [Default policy](docs/streaming-defaults.md).

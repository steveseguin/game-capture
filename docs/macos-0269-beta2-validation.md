# macOS 0.2.69 Beta 2 verification

[Download the Apple Silicon prerelease](https://github.com/steveseguin/game-capture/releases/tag/macos-v0.2.69-beta.2) · [Setup guide](https://steveseguin.github.io/game-capture/macos-guide.html) · [Changes since Beta 1](https://github.com/steveseguin/game-capture/compare/macos-v0.2.69-beta.1...macos-v0.2.69-beta.2)

**Audio delivery improved, but sync still varies.** The Mac app now monitors Core Audio processes on a separate thread so process scans and tap updates cannot block audio delivery. In five short window recordings, Game Capture logged no dropped capture packets and the receiver had no silent 100 ms intervals after startup. Two recordings exceeded the 50 ms sync target.

Beta 2 also includes local stream checks, H.264 settings comparisons, saved media profiles and viewer statistics. Browser transparency reports incompatible FFmpeg options more clearly and no longer counts intentionally skipped frames during negotiation as send failures. The Windows ASIO, NVIDIA and Chunkcast changes are outside this Mac release.

## Packaged workflows

The Apple Silicon app ran on an Apple M1 with macOS 26.4.1. Google Chrome 159.0.8154.59 received the VDO.Ninja streams.

- **Window video and app audio.** Game Capture captured a visible browser window with a moving timecode, flashes and stereo tones. Each run used selected-window audio at 48 kHz. Chrome decoded H.264 video and received Opus audio throughout all five recordings. Publisher diagnostics showed the requested encoder, zero encode failures and zero video or audio send failures.
- **Transparency.** Chrome opened the app's generated viewer link for a transparent 640×360 AppKit window. With both VideoToolbox and x264, Chrome decoded the 1280×360 packed H.264 stream and rendered alpha values of 0, 85, 170 and 255. After a reload deliberately discarded the first announcement, the second restored transparency. Each stage verified five distinct frame identities and the foreground colors.
- **Physical webcam.** The built-in FaceTime HD camera supplied 640×480 video. The app's local stream check encoded 640×360 with VideoToolbox and decoded 354 frames at 29.99 fps. The camera stayed local, with audio disabled.
- **Camera to Chrome.** The GUI published OBS Virtual Camera through VideoToolbox at 1080p30 with a BlackHole stereo input. Chrome displayed 179 distinct frame identities in six seconds with correct orientation. The workflow verified left/right tone separation, mute and unmute, source silence, still and resumed video, a late viewer, Stop and Go Live again.
- **Public ZIP.** The downloaded app launched, required authentication for diagnostics, exported a report without the control token, quit and removed its discovery file. Invalid window, camera and settings requests failed without substituting another camera.

## Recorded A/V timing

Each 30-second run compared flash and tone timing in separate source and Chrome receiver recordings at a 30 fps stream setting. The target was at most 50 ms of additional absolute skew for every matched pulse. Negative medians mean audio arrived earlier relative to video at the receiver. Each row had 13 unambiguous pulse pairs.

| H.264 encoder and output | Receiver frames | Median additional skew | Worst absolute skew | Within target |
| --- | ---: | ---: | ---: | --- |
| VideoToolbox 1280×720 | 905 | −51 ms | 66 ms | No |
| VideoToolbox 1280×720, repeat | 905 | −18 ms | 42 ms | Yes |
| x264 640×360 | 908 | −49 ms | 69 ms | No |
| x264 640×360, repeat | 908 | −34.5 ms | 50 ms | Yes |
| VideoToolbox 640×360 | 908 | −13.5 ms | 28.5 ms | Yes |

A comparison run with the public Beta 1 ZIP and the same x264 settings peaked at 15.5 ms. [Earlier Beta 1 recordings](macos-0269-beta1-validation.md) also exceeded the target on some runs. The short samples do not establish a consistent change in sync, long-term drift or total streaming latency.

In some runs Chrome automation stalled during cleanup after Game Capture had exited and the offline analyzer had written its results. The table uses the completed paired recordings. The runner now saves the analysis before closing Chrome and reports a shutdown timeout separately.

This release check covered one Mac. Minimum-OS hardware, extended sessions, Syphon and OBS Browser Source were outside this round.

## Release integrity

The [tagged commit](https://github.com/steveseguin/game-capture/commit/f565ce5e5c75de2cd8c51eb00882a31e03d713b4) targets arm64 and macOS 14.2 or later. Apple accepted the Developer ID signed app. The stapled ticket, strict signature verification and Gatekeeper assessment passed after extraction from the public ZIP. All 524 bundle entries matched the tested app. The corresponding source archive matched all 16 signed binaries and verified 10,695 payloads.

Both archives and [SHA256SUMS](https://github.com/steveseguin/game-capture/releases/download/macos-v0.2.69-beta.2/SHA256SUMS) downloaded without authentication and matched the uploaded files byte for byte.

| Download | SHA-256 |
| --- | --- |
| [App ZIP](https://github.com/steveseguin/game-capture/releases/download/macos-v0.2.69-beta.2/game-capture-macos-arm64-0.2.69-beta.2.zip) | `b0a05dfe8a115f81281c512041c5c4a361ed0cffc5bd0e67fbf71755d17ef943` |
| [Source and build instructions](https://github.com/steveseguin/game-capture/releases/download/macos-v0.2.69-beta.2/game-capture-macos-arm64-0.2.69-beta.2-source.tar.gz) | `10a5a5dae5c85a81d5c986f581180a9ea76bd185713f1b623eaf0492a9b25b02` |

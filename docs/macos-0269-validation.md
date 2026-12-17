# Game Capture 0.2.69 for macOS

[Stable Apple Silicon ZIP](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-macos-arm64-0.2.69.zip) · [Source and build materials](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-macos-arm64-0.2.69-source.tar.gz) · [SHA-256 checksums](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/SHA256SUMS-macos-arm64-0.2.69.txt) · [Setup guide](https://steveseguin.github.io/game-capture/macos-guide.html)

**Requires Apple Silicon and macOS 14.2 or later.** If you already have an earlier build numbered 0.2.69, quit Game Capture and replace it with the stable download. The updater prompts only for higher version numbers.

## Source and distribution

A fresh arm64 Release build from [`820ab4d0ab71f9b322a0bfb44e36e3f0be55b648`](https://github.com/steveseguin/game-capture/commit/820ab4d0ab71f9b322a0bfb44e36e3f0be55b648) produced the Mac app. Both bundle versions are 0.2.69. The signed plist records that commit and the stable channel. The [v0.2.69 release](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69) retains the Windows tag at `8d500d7412679e80c3e6b4c21323857d59da614f`. Use the dedicated Mac source archive for the Mac build.

| File | SHA-256 |
| --- | --- |
| `game-capture-macos-arm64-0.2.69.zip` | `fef59e9c874f8d1a1ba73544f86c707282da3fcd7899ecf6bbfc93b399f332fe` |
| `game-capture-macos-arm64-0.2.69-source.tar.gz` | `0e0fdc4ec170ae57729ee6664b89c7ef203dd6ed3ce8189a23b387a017925a83` |

Apple accepted the Developer ID submission for Steve Seguin (H3CKR5XB3J). The extracted public ZIP passed strict signature verification, stapled ticket validation and Gatekeeper assessment. All 524 entries matched the stapled app. The only addition to the earlier signed bundle used for the first recordings was the stapled ticket. The source manifest matched all 16 packaged binaries.

## Audio and video timing

[Earlier measurements](macos-0269-beta2-validation.md) showed that two of five runs exceeded the 50 ms target. Core Audio timestamps captured sound as it arrives. The old video path timed pictures at the later output slot. The stable Mac window and camera paths now estimate the time between capture and that slot and apply a smoothed correction to video timestamps. Repeated frames still advance at the output rate.

An M1 MacBook Air running macOS 26.4.1 captured a visible Chrome window with moving timecode, flashes and stereo tones. Game Capture captured the selected application’s audio at 48 kHz and published H.264 and Opus to VDO.Ninja. Chrome 159.0.8154.59 received the streams. Each row compares a 30-second recording of the source with one of the receiver. Subtracting the source’s own flash-to-tone offset isolates the change introduced along the path. Negative values mean audio arrived earlier relative to video.

| Encoder and output | Receiver frames | Matched pulses | Median added offset | Largest absolute added offset |
| --- | ---: | ---: | ---: | ---: |
| VideoToolbox 720p30 | 908 | 13 | +6 ms | 7.5 ms |
| x264 360p30 | 910 | 14 | −26 ms | 27.5 ms |
| VideoToolbox 720p30, final ZIP | 907 | 13 | +18 ms | 44.5 ms |
| VideoToolbox 720p30, repeat | 908 | 13 | +19.5 ms | 22 ms |
| VideoToolbox 720p30, GitHub download | 906 | 13 | +24 ms | 57.5 ms |
| VideoToolbox 720p30, GitHub repeat | 908 | 13 | +4 ms | 13 ms |
| VideoToolbox 720p30, GitHub after automation fix | 908 | 13 | +7 ms | 30 ms |

**91 of 92 pulses were within the 50 ms target.** The first pulse of the first public-download run exceeded it by 7.5 ms, so that run failed the timing criterion. The remaining 12 pulses and both repeats passed. Chrome reported average audio and video jitter buffer delays of 35.7 and 6.3 ms at the first sample, converging to 35.4 and 35.0 ms by the last. No packets were lost in that run. During that run, the sender’s median video timestamp differed from capture time by less than 1 ms in each five-second interval. These observations are consistent with receiver startup buffering. They do not establish a fixed offset to apply on all Macs.

No receiver recording had clipped samples, invalid video frames or a 100 ms silent window after startup. Browser audio recording timestamps had discontinuities of up to 5 ms. The comparison used each decoded frame’s timestamp. It measures recorded media, without measuring physical speaker or display latency.

The first three VideoToolbox recordings and the second public download recording passed the media criteria. In these four runs the automation timed out waiting for Chrome’s launcher pipes to close after Game Capture quit normally. The table reports media measurements separately from those automation failures. The tool now closes the browser’s log pipes after the browser process exits, so a Chrome updater cannot keep them open. The final public ZIP run passed both timing and cleanup with the original thresholds.

## Capture, playback and controls

- **Camera and microphone.** The built-in FaceTime HD camera and MacBook Air microphone stayed local. The packaged VideoToolbox workflow decoded 355 frames at 29.97 fps and 2,375 audio packets with a nonzero signal. For the separate network workflow the GUI published OBS Virtual Camera at 1080p30 with controlled BlackHole stereo input. Chrome showed 177 distinct frame identities in six seconds, correct orientation and separate left/right 440 Hz and 880 Hz tones. Mute, unmute, static video, a late viewer and a stop/start cycle passed.
- **Transparent video.** Chrome opened the generated link for a real transparent window. Both H.264 encoders reproduced alpha levels 0, 85, 170 and 255, including recovery after a viewer reload and a dropped first alpha announcement. The public ZIP repeated this workflow.
- **Syphon and OBS.** A premultiplied Syphon source went through VideoToolbox and the native VDO.Ninja plugin in the OBS Studio 32.2.2 renderer. All 369 paired frames, 120 black-background composites and 140 white-background composites passed. This exercised libobs and its native plugin in isolation. It did not exercise the OBS frontend.
- **Reconnect.** Two controlled signaling interruptions of about 15.5 seconds covered open and password-protected streams. Chrome continued decoding at about 30 fps with 192 kbps stereo audio. Signaling reconnected in about 6.5 seconds in both cases. A late viewer joined alongside the original viewer. Bitrate changes, stop and quit during a pending connection all worked.
- **Preferences and local control.** The GUI switched among window, camera and Syphon audio options, retained per-source selections and handled old settings. Launch Services restored stream ID, room, label, viewer limit, advanced options, gain and limiter settings. The downloaded app required authentication for diagnostics, excluded its control token from exports and removed its discovery file on quit. Missing sources failed without substitution.

## Public delivery

Chrome downloaded the ZIP from GitHub with its original quarantine metadata. The extracted GUI launched twice with private settings on the same Mac. Separate direct downloads of the ZIP, source and checksums matched the local release files. The updater selected the exact stable Mac ZIP and displayed “You’re up to date” on 0.2.69. Warm startup, a failed HTTPS refresh and recovery of cached metadata also passed.

The original nine Windows assets retained their IDs, sizes, digests and download URLs. The downloaded Windows checksum file matched the original byte for byte. Each versioned and latest Windows download URL returned HTTP 200. This release verification used one existing Mac with capture permissions and short sessions. It does not establish first-use permissions on a new machine or long-term drift under sustained load.

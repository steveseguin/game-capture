# Game Capture 0.2.70 for Windows

The [Windows release](https://github.com/steveseguin/game-capture/releases/tag/v0.2.70) was built from [bf37a60](https://github.com/steveseguin/game-capture/commit/bf37a60b224dd383b79ea7727d6fc7e57c13e135). The [0.2.69 downloads for macOS and Linux](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69) remain current.

## Package identity

The [build and signing workflow](https://github.com/steveseguin/game-capture/actions/runs/51531962270) packaged a clean Release build with Qt 6.9.3. The installer, portable executable and application each have a valid, timestamped Windows Authenticode signature from **Steve Seguin**. The portable executable expands to the same files as the ZIP. The extracted payload matches all 86 entries in the release manifest.

| File | SHA-256 |
| --- | --- |
| `game-capture-0.2.70-setup.exe` | `c09eb8008a58c8e9661e3f511e6fe0428f9b25d24a821b4d960fcdd9b0f1281c` |
| `game-capture-0.2.70-portable.exe` | `d49d062ef0846296d9a4f0c622bd55373503319ee694bfa9fe44d18f393b4ec6` |
| `game-capture-0.2.70-win64.zip` | `bb508984e6c1e4f6c93d0f6c1e088753c18dc53a935926736b74cdf57badaa9b` |
| `game-capture.exe` | `180a8223d2ffed44acfc04be3de7f715fb7b464fe532fd093090e839c04958e5` |
| `release-artifact-manifest.json` | `16ce652b7a74d333ed5735a09463fc718cbe776f2865441362d37fd829ebcb6b` |

[Checksums for versioned downloads and their stable aliases](https://github.com/steveseguin/game-capture/releases/download/v0.2.70/SHA256SUMS.txt) also cover the FFmpeg source information archive. The [upload workflow](https://github.com/steveseguin/game-capture/actions/runs/51534208191) used the signed artifacts directly.

## Public downloads and updates

After publication, all nine files downloaded from GitHub matched the reviewed SHA-256 hashes. Windows validated the timestamped signatures on both installer names, both portable executable names and the application extracted from the public ZIP. That application streamed to the public VDO.Ninja viewer in Chrome, which decoded 301 frames in about ten seconds.

The public 0.2.69 application showed the 0.2.70 update and opened the project’s Releases page in the default browser. The public 0.2.70 application reported that it was current with the previous version’s cached response, after a live check and after a restart. Both checks restored the previous user settings.

The [download page](https://steveseguin.github.io/game-capture/gamecapture.html) exposed all eight application downloads by keyboard at 375 and 1440 pixels wide. The five macOS and Linux download URLs and Linux checksum link returned HTTP 200.

## Installation and playback

The [Windows installation and playback run](https://github.com/steveseguin/game-capture/actions/runs/51534204622) exercised a fresh installation and an upgrade from 0.2.69. It checked the installed executable against the ZIP, the registered version and publisher, the signed uninstaller, launch, diagnostics export, shutdown, removal and firewall cleanup.

Two separate Windows hosts used the same signed ZIP for 30 minutes each with software encoding. [Single-stream playback](https://github.com/steveseguin/game-capture/actions/runs/51534204622/job/159267882864) completed 99 iterations. [Dual-quality playback](https://github.com/steveseguin/game-capture/actions/runs/51534204622/job/159267883030) completed 310 viewer cycles. Both passed on the first attempt for every run.

The local Windows release-readiness run passed on the signed ZIP with the two long playback runs handled separately above. The browser checks used [the packaged Qt runtime](https://github.com/steveseguin/game-capture/commit/a0013d49357ab8cd490a24f0d0f9ed19d8fa1586). Coverage included the following workflows.

- Desktop H.264 and VP9 start, browser decode and stop, including capture without the optional Windows border interface.
- Local control and MCP source discovery, live browser playback under request pressure, malformed input and orderly shutdown.
- Update checks against GitHub, cache restarts, browser navigation, network failures and quitting during a request.
- Reconnects, stream ID collisions, automatic, host-only, STUN-only and TURN relay connectivity, and data channel controls.
- Signaling and Control Center negotiation in Edge, Playwright Firefox and installed Firefox.
- Dual-quality playback and role changes, VP9 room quality and the OBS plugin’s opaque and half-transparent Spout workflows.

The 24 native CTest checks, QA contracts, bitrate and encoder policy checks and installer build were additional release gates.

## Capture and encoder measurements

A 1920×1080 Spout sender ran at 60 fps. Game Capture scaled the image to 1280×720 at 60 fps and published to Chrome over local WebRTC. The host has an NVIDIA TITAN RTX, Intel Graphics and an AMD Radeon RX 9060 XT. Each row uses a five-second playback sample. Packet counts cover the entire encoder trace, including startup and shutdown.

All 7,227 submitted pictures produced packets in order. Chrome recorded no packet loss, dropped video frames or backwards source timestamps. Distinct fps counts different capture timestamps at the encoder input. Decoded fps includes repeats. The median and p95 columns measure milliseconds from encoder submission to encoded packet output. They exclude capture, network and receiver time.

| Encoder | Codec | Decoded fps | Distinct fps | Median ms | p95 ms | Returned / submitted |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Auto (NVIDIA MFT) | H.264 | 60.0 | 60.0 | 4.6 | 5.1 | 454/454 |
| NVIDIA MFT | H.264 | 59.9 | 60.2 | 4.7 | 5.3 | 531/531 |
| FFmpeg NVENC | H.264 | 60.0 | 59.3 | 4.8 | 5.7 | 519/519 |
| FFmpeg NVENC | H.265 | 60.1 | 59.4 | 4.6 | 6.0 | 523/523 |
| Intel QSV | H.264 | 59.9 | 59.9 | 5.2 | 6.0 | 508/508 |
| Intel QSV | H.265 | 59.8 | 57.1 | 5.3 | 6.7 | 488/488 |
| Intel QSV | AV1 | 59.8 | 57.3 | 5.4 | 6.4 | 481/481 |
| AMD AMF | H.264 | 59.7 | 59.9 | 5.5 | 6.1 | 519/519 |
| AMD AMF | H.265 | 59.8 | 60.0 | 5.0 | 5.9 | 527/527 |
| AMD AMF | AV1 | 60.1 | 59.9 | 5.6 | 6.4 | 527/527 |
| Software | H.264 | 59.9 | 60.1 | 2.8 | 3.2 | 545/545 |
| Software | H.265 | 59.7 | 60.1 | 5.4 | 6.1 | 538/538 |
| Software | VP9 | 60.0 | 59.9 | 3.6 | 4.3 | 537/537 |
| Software | AV1 | 60.1 | 59.9 | 5.2 | 6.4 | 530/530 |

### Six-channel audio

A temporary ASIO input fixture and a 720p60 Spout source streamed together to Chrome in four 10-second samples. Chrome decoded six-channel Multiopus alongside NVIDIA H.264, Intel HEVC, AMD AV1 and software AV1. Video averaged 59.9–60.0 fps. Neither audio nor video lost packets, and Chrome dropped no video frames. The temporary driver registration was removed after the run.

Median differences between Chrome’s estimated audio and video playout timestamps (audio minus video) were −44, −36.5, −47 and −27 ms respectively. These estimates describe this receiver and setup. A physical audio interface and display can add different delays. Check a recorded event with a matching sound for end-to-end sync.

### Window capture limitation

A separate 1920×1080 window-motion run **failed the 50 distinct fps target**. The window rendered at 57.0 fps and Chrome decoded 59.5 fps, but only 10.3 distinct captures per second reached the NVIDIA H.264 encoder. All 111 distinct submissions were represented in its output. Two runs with the public 0.2.69 package on this host also measured 10.3 distinct fps. The cause is unresolved. Check motion at the receiver even if the reported output rate is 60 fps. The Spout measurements above apply only to the Spout source.

## Viewer IDs

A publisher using `my-game` sends offers for `my_game`. Use **Copy Link** to open the matching viewer address. Remote control clients should use the key returned in `remoteStats` as the `requestAs` target. That key retains the original hyphen. With a password and a hyphenated ID on the signed build, a matching target restored the requested bitrate. A different target left the bitrate unchanged. Video continued decoding afterward.

# Windows issue follow-up, 25 December 2026

These changes are on `main` after 0.2.70. The packaged candidate was a local Release build with the matching Qt 6.10 runtime and bundled FFmpeg. Its executable SHA-256 was `72aae2a05a8afc25e4715752b9be4f8936d17f1fb0823c155c219181ad355422`. No installer or public release was produced.

The host ran Windows 11 Pro build 26200 in a console session with a 1600×900 60 Hz display. The source window used Intel graphics. NVIDIA runs used a TITAN RTX. Browser receivers used local signaling and Chrome 143.0.7499.4. The media checks used local fixtures. The routing dialog used a local Windows input.

## Source selection and audio routing

- [#27](https://github.com/steveseguin/game-capture/issues/27) — Two distinct Spout publishers ran under a base name and the same name with `_2` appended. Across four GUI launches with isolated settings, File → Quit and reopen restored the exact name. When only the neighbour was available, Go Live stayed disabled. Game Capture selected the saved sender when it appeared. A manual override survived the next restart. No broadcast started automatically, and six-channel mode persisted. The active-stream reconnect policy is unchanged.
- [#22](https://github.com/steveseguin/game-capture/issues/22) — The routing dialog now previews the chosen input locally on open and lists the driver's channel names when available. A saved unavailable input stays silent. The six live output meters use the mixed signal after gain, mute and limiting. A two-input Windows device opened for preview and the map `2,1,None,None,1,2` survived a GUI restart. Physical Scarlett and Fireface buffer changes and the live meters on those interfaces still need verification. The [0.2.70 timing warning](windows-guide.md#route-a-windows-audio-interface-to-six-channels) remains in place.

A separate packaged GUI run sent synthetic six-channel audio to a local UDP receiver. The six live meters read 40, 0, 33, 27, 21 and 15 on the 0-60 scale. Decoding the received 48 kHz AAC stream confirmed a silent second channel and the same relative order on the other five. All six bars disappeared after Stop. The static source window showed 29.6 fps output and 0.0 captured during a period without repaints.

## NVIDIA startup and colour

The [earlier changes](windows-nvenc-asio-validation-2026-12-23.md) address H.264 input backpressure ([#21](https://github.com/steveseguin/game-capture/issues/21)), HEVC queue delay ([#25](https://github.com/steveseguin/game-capture/issues/25)) and NVIDIA shutdown ownership ([#20](https://github.com/steveseguin/game-capture/issues/20)). Five Auto and five NVIDIA NVENC H.264 launches with Spout completed on the TITAN RTX, each in a fresh publisher process with two completed activation shutdowns. The reported RTX 2080 Ti crash still needs confirmation on that card.

For [#30](https://github.com/steveseguin/game-capture/issues/30), the Windows FFmpeg H.264 and HEVC NVENC paths use limited-range BT.709 for opaque HD video (width ≥1280 or height ≥720). The scalar and SSE2 converters use the same coefficients. Both the raw input and the encoded output need matching tags to avoid a second matrix conversion. Other encoders, alpha and SD keep their previous conversion.

At 1920×1080 and scaled 1280×720, both codecs decoded at 59.60–60.03 fps with zero reported packet loss. Across six samples of each chart, the maximum absolute RGB channel error was 2/255 on the existing colour patches, 1/255 on 75% bars and 0/255 on the eight-step grey scale. FFprobe on the first received 1080p keyframe of each codec reported `color_range=tv` and BT.709 for matrix, transfer and primaries. macOS display behaviour remains unverified.

## Window motion

[#26](https://github.com/steveseguin/game-capture/issues/26) remains reproducible. The new **captured** rate and diagnostics field `capture_rate` count input frames before pacing. The benchmark separately reads embedded picture IDs. Source draws count animation callbacks, which cannot establish physical display presentation.

| Six-second window run | Source draws/s | Decoded fps | Distinct viewer pictures/s | Repeated viewer callbacks |
| --- | ---: | ---: | ---: | ---: |
| Frame trace enabled | 56.96 | 59.46 | 11.99 | 204 of 276 |
| Frame trace disabled | 57.00 | 59.50 | 11.97 | 187 of 259 |

Both runs showed 72 distinct pictures, no unreadable IDs and no reported packet loss. Over the full traced process including setup, Windows Graphics Capture delivered 124 arrivals. The publisher accepted 124 frames, rejected zero and submitted 498 frames with 101 picture changes. Every submission before teardown had a matching packet. The signed 0.2.70 comparison also had low cadence (12.46 distinct submitted timestamps/s). The [standalone probe](windows-nvenc-asio-validation-2026-12-23.md#capture-cadence) previously saw 50–53 arrivals in five seconds on this host. A second Windows desktop with independently verified presentation timing is still needed. No encoder or capture interval defaults were changed for this issue.

## WebRTC feedback

### Audio

For [#28](https://github.com/steveseguin/game-capture/issues/28), Game Capture advertises generic NACK for Opus and multiopus. Chrome did not automatically echo it in the answer. The local viewer enabled feedback explicitly.

**Viewer integration** — After codec selection and before `setLocalDescription(answer)`, preserve or add one `a=rtcp-fb:<pt> nack` line in the matching audio section for the offered and selected Opus or multiopus payload. Use the final negotiated payload number. In these runs stereo and rewritten multiopus used 111, while native multiopus used 112. Honour an explicit `noNacks` setting and leave unrelated payloads and media sections alone. Allow enough playout time for recovery. The public VDO.Ninja viewer was unchanged.

Four runs used synthetic six-channel input, 384 kbps Opus, RED off, a 400 ms receiver target and 45 ms relay delay in each direction. Two runs used native multiopus and two used the rewritten mapping. Each had a simultaneous stereo viewer. Measured round trips were 92–104 ms. All eight receivers requested repairs, all 64 isolated drops returned, final packet loss was zero and channel checks passed. One receiver counted 481 concealed samples over the session. With no added path delay, some runs issued no audio requests at all. Earlier mixed audio/video loss also left unrecovered audio. These results do not establish dropout-free playback under the reporter's event pattern.

### Video

For [#29](https://github.com/steveseguin/game-capture/issues/29), direct video now retains up to 1.5 seconds of history by default, capped per track at 4,096 packets and 8 MiB. Repeated requests within 50 ms are suppressed. Repairs preserve the original SSRC and sequence number. Native WHIP retains its negotiated RTX path.

The 1080p60 Spout stress run used 12 Mbps, an 800 ms viewer target, 450 ms of additional feedback delay, one withheld packet per 1,500, ten seconds of loss and 1.2 seconds to settle.

| Encoder | Returned | Farthest resend (packets) | Oldest resend | Fresh captures/s | Decoded fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| H.264 NVENC | 10/10 | 759 | 467 ms | 59.78 | 55.34 |
| HEVC NVENC | 10/10 | 686 | 461 ms | 59.69 | 53.36 |

Both viewers reported zero unresolved packet loss after settling. Both failed the 58 fps cadence requirement. The longer history repaired packets beyond the old 512-packet limit. Playback under sustained burst loss remains open.

### Repeated loss comparison

A second local pattern added 45 ms in each direction. For 12 seconds the relay dropped one video packet per 3,000 and discarded retransmissions of each missing packet for its first 380 ms. After that, only another request from the browser could recover it. The receiver target remained 800 ms. Each build ran once per codec in each order, first release then candidate and then the reverse.

| Build and codec | Packets returned after 380 ms | Viewer freezes | Total frozen time | Decoded fps |
| --- | ---: | ---: | ---: | ---: |
| 0.2.70 H.264 | 0/12 | 14 | 8.145 s | 37.40, 45.20 |
| Candidate H.264 | 4/12 | 4 | 0.921 s | 57.06, 56.91 |
| 0.2.70 HEVC | 0/12 | 8 | 4.175 s | 48.43, 48.55 |
| Candidate HEVC | 8/12 | 4 | 1.314 s | 57.20, 56.75 |

The candidate recovered 12 of 24 packets and reduced the observed freeze count from 22 to 8 across these short runs. All runs failed the zero-loss requirement. A longer sender history only helps while the viewer continues requesting retransmissions. The relay pattern is synthetic and cannot predict performance at a specific event.

## Repeating the checks

Use the packaged executable and disposable output folders. Keep both Spout processes on the same GPU. Run each workflow separately.

- `native-qt/e2e/windows-spout-restore.py` takes `--publisher`, `--sender` (the built Spout fixture) and `--reports`.
- `native-qt/e2e/windows-input-routing.py` takes `--publisher`, `--reports` and an exact two-input `--device` name.
- Run `node native-qt/e2e/windows-nvidia-loopback.js <exe> <reports> 1 6 --motion` and repeat with `--no-trace`. For colour or loss, run `spout_test_sender` at 1920×1080 and 60 fps with `--pattern=color-bars` or `--pattern=detail`. Replace `--motion` with `--spout-sender=<name> --cases=ffmpeg_nvenc.h264,ffmpeg_nvenc.h265` and append `--color-bars` or `--delayed-nack` respectively. Use 10 seconds for delayed feedback. For repeated loss of the same packet use the detail pattern with `--retry-loss` for 12 seconds. The colour check requires the updated fixture.
- Run `node native-qt/e2e/six-channel-packaged-e2e.js --publisher=<exe> --output=<folder> --audio-nack=true --synthetic-capture=true` with the desktop QA environment installed. Repeat with `--native-multiopus=true`. The loss relay is local only.

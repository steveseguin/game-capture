# Windows 0.2.69 RC 1 validation

The [Windows prerelease](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69-rc.1) is for hardware rehearsals. Its [source](https://github.com/steveseguin/game-capture/commit/535ddf64b47e06955e94da1b432dc9f805b33cd9) is fixed at `535ddf6`. The app's internal version is 0.2.69. Windows 0.2.68 remains the stable release.

- [Signing workflow](https://github.com/steveseguin/game-capture/actions/runs/49901908762) and [download verification](https://github.com/steveseguin/game-capture/actions/runs/49904630971) succeeded. The app from the win64 ZIP, portable executable and installer had valid timestamped Steve Seguin signatures. The four versioned downloads matched the release plan. Every public download was fetched again and its SHA-256 compared with the staged bytes. RC checksum entries cover only the four versioned files.
- The Windows workflows below used **game-capture.exe extracted from the signed ZIP**, SHA-256 `4fb184df9b9e042f9f2a089c8dbefee0db2871274e99e250fb5add9ceff7469e`, except for the two-hour run explicitly identified below. The installer and portable wrapper were signature-checked. The installed stable copy was left in place.
- See the [hardware checklist](windows-0.2.69-rc-checklist.md) and [earlier development builds and baseline](windows-input-validation-2026-12-16.md). The GPU and physical ASIO hardware named in the reports were unavailable here.

## ASIO input and receiver output

An independent process generated eight distinct tones with a smooth, periodic level change synchronized to a white reference window flash. JackRouter received eight JACK2 signals. A separate two-input path used Windows playback through Realtek Digital Output and FlexASIO capturing that endpoint's WASAPI loopback. Chrome decoded six-channel multiopus and stereo Opus simultaneously via local WebRTC. All rates below were 48 kHz.

| Driver and source | Map | Duration | Packets per receiver | Maximum skew between slots | Median video minus audio, six / stereo |
|---|---|---:|---:|---:|---:|
| JackRouter, 512 frames | 8,7,3,4,1,2 | 35 s | 3,500 | 0.083 ms | 38.2 / 48.4 ms |
| FlexASIO, 480 frames | 2,1,off,off,1,2 | 25 s | 2,500 | 0.042 ms | 20.3 / 20.2 ms |

Both short runs passed the decoded PCM checks for routing, stereo mix, gain, gaps, clipping and high-frequency impulses. Both had zero packet loss, concealment, source underruns and dropped ASIO blocks. Listening to short decoded excerpts confirmed the expected tone changes and muted slots. No unexpected clicks were audible in those excerpts. The automated checks covered the full runs. The receiver times include the window compositor, encoding and browser delivery. Physical speaker and display latency remain unmeasured.

The desktop app showed all eight inputs. Preview on 2,1,off,off,1,2 showed In2, In1, None, None, In1, In2. The four active meters moved while the other two stayed at zero. With the source disconnected, the app displayed the −60 dB warning. The saved route was restored after restart.

**Intentional driver resets.** During a separate 28-second digital loopback session the FlexASIO buffer changed from 480 to 960 frames and back. The driver requested both resets. The app released it and opened the same device again in 20–21 ms each time, retaining the route. Both receivers reported 2,795 packets, zero packet loss and 4,320 concealed samples (90 ms total). **This fails the zero-concealment requirement.** Driver shutdown interrupts delivery and the receiver fills in missing audio. The app now tries the first reopen immediately and backs off on subsequent attempts. Change buffers before going live.

### Continuous reception

The primary peers stayed connected while a third receiver joined and left every 30 minutes, alternating six channels and stereo. Each run used the JackRouter map 8,7,3,4,1,2 with a 512-frame buffer. The analyzer inspected every decoded 10 ms audio block and checked for expected tones once a second. Drift is the last quarter's median video minus audio offset less the first quarter's median.

**Two hours under load, December 16.** The locally packaged, unsigned Release build with the same application changes (`5b3af6a5711e91ea79b4748090a1e3169cf82f97aedc4593de797696d946e91e`) completed four additional receiver joins. ASIO reported 675,540 callbacks, zero dropped blocks and zero source underruns. Each receiver got 720,131 packets, with zero loss, concealed samples, detected gaps, clips or impulses. All 43,212 six-channel tone checks passed.

**The two-hour run failed the 150 ms A/V limit.** Both receivers matched 3,599 of 3,601 audio marks. Median offsets were 39.1 / 58.2 ms, quarter-to-quarter changes +0.4 / −13.1 ms and worst absolute offsets 208.7 / 215.6 ms. Both missed flashes during repeated starts of other GPU sessions. This coincidence alone cannot locate the delay. Subsequent measurements include the reference window's flash request time, phase in the audio cycle and gaps in received video.

**Signed build, 56 complete minutes, December 16.** The session was stopped at the user's request. Only complete snapshots before shutdown are counted. Both receivers received 336,002 packets each and matched all 1,680 flash and tone pairs. Each had zero packet loss, concealed samples, gaps, clips and detected impulses. All 20,160 direct tone and 26,880 stereo mix tone checks passed. Median offsets were 39.5 / 39.1 ms, quarter-to-quarter changes +0.5 / +0.6 ms and worst absolute offsets 117.2 / 115.8 ms. The source reported zero underruns and ASIO reported zero dropped blocks. No other encoder workloads were launched during this interval. This is a partial observation only.

### Logitech C920 and Scarlett Solo USB, December 16

The signed ZIP application captured live C920 video in seven short camera sessions. The publisher and Chrome receivers used a local signaling server, host ICE and muted playback. The receiver sampled decoded frames in memory to check size, cadence and picture changes. It measured decoded audio levels and transport counters. Each observation covered 5–11 seconds after connection.

| Audio device and path | Video | Receiver observations | Decoded fps |
|---|---|---:|---:|
| C920 microphone, Windows shared | 720p, software H.264 | 1 | 29.90 |
| Solo, Windows shared | 1080p, Auto | 2 | 29.99 |
| C920 microphone, Windows shared | 1080p, FFmpeg NVENC fallback | 2 | 29.99–30.07 |
| C920 microphone, Windows shared | 1080p, NVIDIA H.264 Encoder MFT | 2 | 29.99–30.05 |
| C920 microphone, FlexASIO | 720p, Auto | 2 | 29.93–29.99 |
| Solo, FlexASIO | 720p, Auto | 2 | 29.93–29.99 |
| C920 microphone, Windows shared, viewer changes | 720p, Auto | 6 | 29.89–29.99 |

- **Receiver output.** Across 17 observations, Chrome delivered 3,836 video frames and received 12,800 audio packets. The counters showed zero lost audio or video packets, dropped video frames, freezes, clipped audio samples or concealed samples during measurement. The longest measured video interval was 51 ms. In the viewer-change session two original receivers remained connected while a third six-channel receiver left and a stereo receiver joined. Measurements before and after the change passed. All publishers exited cleanly.
- **Encoder selection.** With normal Windows graphics preferences, a request for NVIDIA fell back to FFmpeg NVENC after MFT activation returned `0x8000ffff`. With the high-performance GPU selected temporarily for the signed executable, the NVIDIA H.264 MFT activated. The temporary preference was removed. This distinction matters when reproducing #20 or #21.
- **Live microphone.** Both C920 microphone channels carried signal at 16 kHz, including through FlexASIO with 160-frame buffers. Chrome decoded at 48 kHz. With the route 2,1,off,off,1,2 the correct four meters moved, the muted slots stayed silent and the route survived an app restart. The receiver also preserved the duplicate and muted positions with 1,2,1,off,off,2.
- **Solo inputs.** Windows exposed two channels at 44.1 kHz. No microphone or instrument was attached. FlexASIO delivered 1,282 callbacks of 441 frames without a dropped block. The desktop preview showed the two driver names, flagged silence below −60 dB and restored routing after restart. The low input noise was consistent with the independently measured endpoint.
- **Solo digital playback.** Separate 440 Hz left and 660 Hz right signals appeared in the correct channels of the Solo's Windows playback loopback. A further 14-second session used quiet 300 and 500 Hz tones, the Solo playback endpoint, WASAPI loopback through FlexASIO and the six-slot route 2,1,off,off,1,2. The app received 2,169 callbacks with zero dropped blocks. Each Chrome receiver got 1,400 packets and matched all seven reference flashes. Maximum channel skew was 0.062 ms. Video minus audio ranged from −14.9 to +31.0 ms. No clipping, abnormal impulses, gaps, loss or concealment were detected. Short decoded tone excerpts sounded clean.

The timing markers came from a reference window. The camera sessions did not measure physical lip sync. The observations above cover the Microsoft USB driver and FlexASIO.

### Native Focusrite USB ASIO on a Scarlett Solo 3rd Gen

After installation of driver 4.150.0.432, the signed app listed the USB ASIO driver but could not initialize it. The camera continued streaming while both receivers counted zero audio packets. A separate ASIO host also failed to initialize the driver, which returned `0x54f`. Windows showed the USB driver stopped and a device restart pending. Unplugging and reconnecting the Solo started the driver, cleared the restart flag and allowed both applications to open it without rebooting Windows.

The signed app then opened two native inputs at 48 kHz with 192 frames per buffer. All four runs used live C920 video and exited cleanly.

| Scenario | ASIO callbacks | Audio packets across receiver observations |
|---|---:|---:|
| 1080p Auto, six-channel and stereo, map 2,1,off,off,1,2 | 3,687 | 2,002 |
| 720p Auto, third receiver replaced, map 1,2,off,off,2,1 | 4,320 | 2,400 |
| 1080p software, stereo, simultaneous Windows playback | 3,586 | 1,000 |
| 1080p NVIDIA H.264 MFT, map 1,off,2,off,1,2 | 2,935 | 1,400 |

- Across 14,528 callbacks there were zero dropped ASIO blocks. Eleven short receiver observations covered 2,034 decoded video frames and 6,802 audio packets with no reported loss, video freezes, dropped frames, clipped samples or concealment. Packet totals count copies at concurrent receivers. Callback totals include startup and shutdown.
- Preview showed the two driver names, rejected an unavailable input, identified an all-muted route and restored the saved route after an app restart. The silence warning was absent at the first four-second check and appeared on retry. In a separate seven-second measurement, idle input 1 averaged −73.1 dBFS but one buffer peaked just above −60 dBFS. A peak like that restarts the three-second warning timer. Input 2 averaged −101.8 dBFS.
- While the app used native ASIO input, Windows playback loopback verified distinct 440 Hz left and 660 Hz right tones on the Focusrite endpoint. Separately, an independent full-duplex ASIO host supplied low-level tones to the two native output buffers while reading both inputs. It received 649 callbacks with alternating buffer indices and no reported resets.

Both analog inputs were unplugged. These results establish driver operation, transport and digital channel mapping. They cannot establish physical output levels, analog bleed, click-free audio with a live instrument, physical lip sync or six independent hardware channels. The Solo has two analog inputs.

## NVIDIA H.264 (#20 and #21)

The Windows host had a TITAN RTX with driver 610.47. Each session used the NVIDIA H.264 Encoder MFT, covering both Auto and NVIDIA NVENC. A separate process drew a moving WebGL scene with a 1920 × 1080 framebuffer on the same GPU. The target was 1080p60 at 12,000 kbps. The source rendered at about 56–57 fps, so the received frame count includes repeats. The five-minute sessions used separate Chrome receivers.

| MFT input | Sessions | Submissions | Decoded fps | Publisher CPU, host share | Highest session p95 submit to packet | Mean absolute RGB error |
|---|---:|---:|---:|---:|---:|---:|
| Default ARGB32 | 2 × 300 s | 36,120 | 59.44–59.45 | 1.335% | 24.48 ms | 9.65 |
| NV12 | 2 × 300 s | 36,125 | 59.45–59.48 | 1.376% | 24.53 ms | 1.04 |
| Default ARGB32 | 20 × 6 s | 11,675 | 59.23–59.71 | 1.307% | 24.54 ms | 9.63 |
| NV12 | 20 × 6 s | 11,653 | 59.13–59.73 | 1.355% | 24.60 ms | 1.04 |

All 44 sessions finished cleanly. The encoder completed 88 drains. The traces showed no unmatched submissions before teardown, no input backpressure and no receiver packet loss. The app also completed 10 desktop **Test Stream** starts and stops in each encoder mode, using its local decoder. Those 20 starts completed 40 drains. The 44 live sessions used headless mode with local signaling.

NV12 improved reproduction of the reference patches on this machine at a small CPU cost. The color statistic compares the center pixels of eight flat patches across six decoded frames on a 0–255 scale. It cannot establish overall visual quality or behavior on another GPU. Submission latency excludes capture, network and browser decoding. The default remains unchanged. The checklist describes the per-session NV12 comparison.

The earlier frame-loss pattern on 0.2.68 was consistent with waiting for input without collecting ready output. The revised wait services both. Longer transform stalls occurred in a few earlier ARGB32 runs and remain unexplained. The original Go Live crash never reproduced locally, including on the old version. The change to wait for drain completion addresses a possible teardown race. The RTX 2080 Ti crash and RTX 4070 Laptop throughput both need independent confirmation.

## Custom resolution (#3)

In the signed Windows app, a moving window was selected in the desktop UI and published to a local RTMP receiver. Each size was entered in **Advanced → Resolution**. FFmpeg decoded eight seconds from each recording and verified the dimensions and strictly increasing presentation timestamps.

| Entered and decoded size | Frames | Decoded fps | Longest frame interval |
|---|---:|---:|---:|
| 2560 × 1440 | 240 | 29.97 | 38 ms |
| 2560 × 1080 | 240 | 29.91 | 38 ms |
| 3840 × 2160 | 240 | 29.92 | 39 ms |
| 720 × 1280 | 240 | 29.91 | 38 ms |

The app rejected 1921 × 1080 before publishing and restored 2560 × 1080 after restart. The desktop automation used Pillow 13.0.0 with an isolated settings directory. Existing user settings were unchanged.

## Chunkcast (#17)

The signed package ran audio-only and video sessions, each with and without `--fresh-frames`. Only the audio-only case with the flag warned. The receiver decoded 6.63–6.79 seconds of audio in each run and video in both video cases. The CLI previously ignored an explicitly requested video-only option without reporting it.

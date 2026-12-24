# Windows resize latency and image quality, 2026-12-24

The encoder's BGRA resize step now processes several color channels and pixels together on SSE2 machines. Exact half-size output uses the rounded average of each 2×2 source block. Other ratios keep the previous pixel centers, weights and single rounding step. The scaler writes the fitted picture once and fills only the surrounding margins. Alpha follows the same interpolation as color. The Windows Media Foundation path can write a resized RGB32 picture straight into the encoder sample, saving a full-frame copy. Buffer reuse stays limited to the original same-size case. Input validation checks the last visible byte of the last BGRA row and allows omitted trailing padding.

## Packaged 1080p60 to 720p60 comparison

Compared [the previous package](windows-software-encoder-latency-2026-12-24.md) at `6f66167` with the revised unsigned Windows x64 Release ZIP, SHA-256 `d7e53ff8ac5537fa3dcf9b73360c5ab15caf471264aa383ff32545d0ce90db20`. The host ran Windows 11 on an Intel Core Ultra 7 265K. Both packages used the same FFmpeg binary, 1080p60 Spout source, 720p60 output, local WebRTC signaling and Chrome. A temporary ASIO fixture replayed an existing six-channel recording through Opus. Each configuration had a six-second observation window. The publisher traces include startup and shutdown.

Submission to packet includes resizing and encoding. Display age starts at the time drawn into the source and ends at Chrome's expected presentation time. Each column shows a median in milliseconds. The summary gives each configuration equal weight and uses unrounded timings from the traces.

| Encoder | Packet before | Packet after | Display before | Display after |
| --- | ---: | ---: | ---: | ---: |
| auto.h264 | 9.09 | 4.58 | 63 | 69 |
| nvenc.h264 | 9.09 | 4.59 | 63 | 59 |
| ffmpeg_nvenc.h264 | 9.50 | 5.26 | 71 | 61 |
| ffmpeg_nvenc.h265 | 9.22 | 5.03 | 77 | 65 |
| qsv.h264 | 9.77 | 5.65 | 64 | 63 |
| qsv.h265 | 10.04 | 5.81 | 71 | 54 |
| qsv.av1 | 10.07 | 5.81 | 61 | 64 |
| amf.h264 | 10.30 | 6.08 | 65 | 68 |
| amf.h265 | 9.51 | 5.40 | 74 | 67 |
| amf.av1 | 10.22 | 6.00 | 62.5 | 61 |
| software.h264 | 7.50 | 3.21 | 62 | 60 |
| software.h265 | 9.93 | 5.63 | 72 | 69 |
| software.vp9 | 8.22 | 3.98 | 70 | 65 |
| software.av1 | 9.72 | 5.59 | 73 | 67 |
| **Median** | **9.61** | **5.49** | **67.5** | **64.5** |

### What the timings show

- All 14 configurations produced packets sooner at the median. The median of their 95th percentiles fell from 10.14 to 6.08 ms. After excluding the first 60 submissions per stream, no measured submission exceeded 16.67 ms. The largest remaining delay was at startup. Intel HEVC took 469 ms for the first output compared with 454 ms before. The application still replaces the probe process to keep probe frames out of the stream.
- For explicit NVIDIA H.264 MFT, the intermediate package with the new scaler took 5.28 ms at the median. Writing RGB directly into the sample brought that to 4.59 ms on the final run. Automatic selection also used that MFT, moving from 5.08 to 4.58 ms.
- Median publisher CPU use fell from 2.92% to 1.97% of the machine, excluding FFmpeg and Chrome. Median display age rose for automatic H.264, Intel AV1 and AMD H.264. The receiver also buffers video, and the relative timing of the source and display affects these short runs.
- All 8,006 revised submissions matched returned packets in order. Six reused a capture, compared with five of 7,995 before. Chrome decoded 59.81–60.32 fps and reported zero dropped video frames and zero packet loss for both audio and video. Two of 4,545 readable browser timestamps repeated, compared with two of 4,544. None went backwards.

### Repeat measurements for the three higher display medians

Two additional video-only comparisons used the same input and output sizes with six seconds per mode. The first ran the previous package first. The second reversed both the package and encoder order. Each cell below shows the previous package followed by the revised package, in milliseconds.

| Mode | Display, first pair | Display, second pair | Packet, first pair | Packet, second pair |
| --- | ---: | ---: | ---: | ---: |
| Automatic H.264 | 80 → 69 | 80 → 80 | 8.82 → 4.60 | 8.53 → 4.18 |
| Intel AV1 | 66 → 65 | 69 → 59 | 9.61 → 5.48 | 9.49 → 5.38 |
| AMD H.264 | 71 → 71 | 81 → 70 | 9.72 → 5.70 | 9.67 → 5.61 |

All six pairs showed lower packet delivery times. Median display age was lower in four pairs and unchanged in two. All 6,556 submissions across the 12 streams matched packets in order, with no receiver drops or packet loss. The video-only repeats cannot rule out a difference when streaming audio.

### Audio and sync

Median audio lead went from 27.75 to 21.75 ms. This compares delivery of a decoded audio marker with expected video display for the corresponding source instant. Chrome received six-channel Opus and matched 44 markers before and 43 after, with no gaps within any stream. The median absolute video timestamp error relative to capture was about 0.11 ms in both runs.

Chrome reported 3,467 concealed samples in the baseline and 3,988 in the revised package, across six concealment events in each set. All were already counted at the first browser statistics sample, taken after roughly 0.8–1.3 s of audio. During an intermediate comparison AMD AV1 and software VP9 each had an additional 480-sample event around 1.1 seconds. Separate 25-second repeats with that scaler and the baseline recorded 480 samples each across the two modes, all at startup. These observations do not establish a cause for startup concealment.

A separate one-minute software AV1 experiment aligned forced keyframes with the 60-frame GOP. It eliminated the extra 30-frame gaps, but median display age was 90 ms, within the prior 88–92 ms range. Removing those extra keyframes can increase the average wait for a new viewer. The shipped keyframe schedule, bitrate, pacing and audio clock are unchanged.

### Other sizes and decoded colors

- With 1920×1080 input and 960×720 output, the fitted image is 960×540 with black bars above and below. Chrome decoded NVIDIA H.264 MFT, software AV1, VP9 and HEVC. All 2,065 submissions matched packets in order. The maximum channel error at the eight reference color centers was 2 out of 255 for all three software encoders. NVIDIA measured 21 in both the baseline and revised packages. The sampled margins were black in all four sessions.
- At 3840×2160 input and 1920×1080 output, NVIDIA H.264 MFT, AMD H.264 and software AV1 decoded in Chrome at 29.93–30.10 fps. The trace matched all 761 submissions in order. Chrome read all 431 sampled timestamps. Software AV1 had two repeats and none went backwards.
- At 1280×720 input and 1920×1080 output, NVIDIA H.264 MFT, software H.264 and FFmpeg NVIDIA HEVC decoded at 59.81–60.03 fps. All 1,516 submissions matched packets in order. Chrome read 648 of 648 timestamps with 12 repeats and none going backwards.
- Fitting 1920×1080 into 1280×540 left black margins on both sides. The maximum sampled RGB value there was zero for NVIDIA H.264 MFT, Intel HEVC and AMD AV1. The maximum color errors were 21, 2 and 2 respectively. All 1,470 submissions matched packets in order.
- At 1920×1080 with no resize, NVIDIA H.264 MFT and software AV1 decoded at 59.77 and 60.09 fps. All 1,005 submissions matched packets in order. Chrome read 435 of 435 timestamps with four repeats and none going backwards.

## Isolated resize profile and regression gates

A local MSVC Release harness alternated the old and revised implementations, checked every byte including padding and timed the resize call. It used unaligned buffers, nonzero padding colors and these image sizes. The medians are milliseconds.

| Source | Destination | Before | After |
| --- | --- | ---: | ---: |
| 1920×1080 | 1280×720 | 3.66 | 0.79 |
| 2560×1440 | 1920×1080 | 8.24 | 2.43 |
| 3840×2160 | 1920×1080 | 8.37 | 1.65 |
| 1920×1080 | 960×540 | 2.08 | 0.21 |
| 1440×1080 | 1280×720 | 2.89 | 0.67 |
| 1280×720 | 1920×1080 | 8.17 | 1.82 |
| 1065×1811 | 853×497 | 0.72 | 0.23 |

The harness also compared 2,000 random geometries and repeated the byte comparisons under AddressSanitizer. All outputs matched. The checked-in regression gates compare the scalar and SIMD paths against an independent bilinear reference, including extreme colors, alpha, odd widths, one-pixel inputs, row padding and margins.

Both the Media Foundation and external FFmpeg gates reject a BGRA frame missing its final byte. The external gate also accepts a complete final row without trailing padding. For the optional linked FFmpeg backend, a conflicting local timestamp name and missing handover methods prevented compilation. The encoder translation unit now compiles against local FFmpeg 8.1 headers and declines unsupported handover preparation. This backend had a compile check only. Its existing hardware and codec selection is incomplete, including for VP9 and AV1. It remains disabled. The Windows package uses the external process and Media Foundation backends.

The seven Qt regression suites reported 147 passes and no failures. Two checks skipped because physical audio lifecycle stress was off and Spout frame counting was disabled. The video snapshot, video control and audio sample clock gates also passed.

## Repeating the video measurements

Use the [Windows loopback setup](windows-spout-latency-2026-12-23.md#repeating-the-video-measurement) with an extracted package and a 16:9 sender at 1920×1080. The video runner accepts an output resolution and records Chrome's mean jitter buffer delay, mean decode time and received bitrate over the observation window.

```powershell
$cases = 'auto.h264,nvenc.h264,ffmpeg_nvenc.h264,ffmpeg_nvenc.h265,qsv.h264,qsv.h265,qsv.av1,amf.h264,amf.h265,amf.av1,software.h264,software.h265,software.vp9,software.av1'
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 6 --resolution=1280x720 --spout-sender=GCQA --timestamps --profile-cpu "--cases=$cases"
```

For the margin check, restart the sender with `--pattern=color-bars`. The runner samples both outer edges when the margins are at least eight pixels wide.

```powershell
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 5 --resolution=960x720 --spout-sender=GCQA --color-bars "--cases=nvenc.h264,software.av1,software.h265,software.vp9"
```

The A/V comparison used a separate local harness. These results cover one Windows computer and a local receiver. They exclude physical audio hardware, speaker and display latency, and remote network conditions.

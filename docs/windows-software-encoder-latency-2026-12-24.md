# Windows software encoder latency and sync, 2026-12-24

## What changed

AV1 keyframes dominated the slowest 1% of software AV1 submissions in the [previous Windows run](windows-spout-latency-2026-12-23.md). A separate experiment found that after a brief encoder stall, software AV1 and VP9 could keep returning the previous picture indefinitely, even while Chrome reported 60 fps.

- Normal low-latency software AV1, VP9 and bundled software HEVC now receive I420 directly for even frame sizes. This skips FFmpeg's NV12 deinterleave and keeps the limited-range BT.601 conversion and color tags.
- With bundled libaom and at least eight logical processors, AV1 divides frames into 2×2 tiles from 1280×720 and 4×4 from 1920×1080, including portrait orientations. It uses up to half the logical processors, capped at eight workers. The speed preset, bitrate settings and keyframe schedule are unchanged.
- On single-tier WebRTC streams, software AV1 and VP9 can return a delayed picture and its successor together. Both retain their original timestamps. They share the previous wait limit per submission, 50 ms for AV1 and 100 ms for VP9 at 60 fps. A shorter experimental limit caused avoidable queueing under load.
- The two-picture path requires a caller that accepts both outputs. Alpha, lower-quality peers, direct fallback and external video output keep their existing single-packet behavior. Custom FFmpeg options and protected VP9 encoding retain their previous path.

## Packaged Windows comparison

The baseline was `f2c82d2`. The revised unsigned Windows x64 Release ZIP has SHA-256 `7616319abffc4a6449fe29186276f0b09c003107b92ed4a8b6f5acfcc39091f4`. Both used a Windows 11 host with an Intel Core Ultra 7 265K, a timestamped Spout sender, local WebRTC signaling and Chrome. The A/V runs used an ASIO fixture replaying a six-channel recording through Opus.

Submission to packet measures elapsed time from entering the encoder to receiving the matching compressed picture. The trace includes startup and shutdown. Display age uses the source's visible timestamp and Chrome's expected presentation time. Audio lead compares delivery of a decoded marker with the expected display time for video from the same source instant. These measurements exclude physical audio devices, speakers and monitors.

### One-minute 1080p60 software AV1 runs

Each row covers one session, in run order. Times are in milliseconds. Keyframe and inter-frame medians come from the publisher trace, including the first frame. The remaining columns show all-picture p99, median display age, median audio lead and Chrome's decode rate.

| Package | Keyframe | Inter frame | All p99 | Display age | Audio lead | Decoded fps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Baseline 1 | 41.57 | 7.98 | 41.57 | 90 | 44.07 | 58.73 |
| Revised 1 | 21.82 | 6.00 | 22.25 | 92 | 44.71 | 59.87 |
| Revised 2 | 21.30 | 5.76 | 21.29 | 88 | 35.54 | 60.00 |
| Baseline 2 | 42.17 | 7.99 | 42.06 | 81 | 33.62 | 58.76 |

The first revised session included one 101.31 ms keyframe. The next two packets took 29.59 and 9.54 ms. All 3,793 submissions returned in order. Chrome saw six repeated timestamps out of 3,211 readable timestamps and 480 concealed audio samples. The first baseline had zero repeats and zero concealed samples.

Both pairs show faster packet production and higher decoded frame rates. Neither shows lower median viewer delay. Chrome's average video jitter buffer delay increased from 20.61 to 32.07 ms in the first pair and from 21.50 to 30.76 ms in the second, measured from the changes in cumulative delay and emitted frame count. The received bitrate for this simple scene rose from about 589 to 689 kb/s. All four runs matched 30 audio markers each without gaps and reported zero packet loss and zero dropped video frames. The second revised session returned all 3,801 submissions in order.

### Fourteen 1080p60 configurations

Six-second Chrome measurement windows covered AMD AMF and Intel QSV H.264, HEVC and AV1, automatic and explicit NVIDIA H.264 MFT, FFmpeg NVENC H.264 and HEVC, and software H.264, HEVC, AV1 and VP9. Each selected its expected encoder and receiver codec. This host's TITAN RTX lacks AV1 encoding.

| Software codec | Baseline median ms | Revised median ms | Baseline p99 ms | Revised p99 ms |
| --- | ---: | ---: | ---: | ---: |
| H.264 | 4.07 | 3.98 | 5.04 | 4.76 |
| HEVC | 8.67 | 8.37 | 15.01 | 13.91 |
| AV1 | 7.96 | 5.97 | 40.76 | 21.95 |
| VP9 | 4.53 | 4.53 | 5.74 | 5.88 |

All 8,028 revised submissions produced matching packets in order. Seven reused a capture. Chrome decoded 59.92–60.15 fps with zero dropped video frames and zero reported audio or video packet loss. Median submission-to-packet time for each hardware configuration stayed within 0.15 ms of baseline. FFmpeg NVENC HEVC measured 7.16 ms and H.264 measured 6.83 ms.

Across configurations the median display age went from 66 to 64 ms. Median audio lead went from 21.94 to 14.61 ms. Both runs matched 43 audio markers with no gaps within a stream. Chrome reported 6,822 concealed audio samples, up from 5,026. Eight of 4,547 readable video timestamps repeated, up from one of 4,549. None moved backwards. These comparisons give each configuration equal weight. The markers measure decoded audio delivery, so a fixed sync correction based on these short sessions could make other receivers worse.

### Frame rate, resizing and color

- At 1080p30, software AV1, VP9 and HEVC returned all 859 submissions in order. The 95th percentile of the outstanding count at submission was one for all three. Chrome decoded at 29.90–29.95 fps.
- The 1080p60 color run sampled eight known RGB bars over six decoded frames per codec. All three software encoders measured a maximum error of two levels per channel out of 255, with mean absolute error 0.375. The trace matched all 1,540 submissions in order.
- Resizing the 1080p60 source to 720p60 exercised 2×2 AV1 tiles and the scaled conversion for all three software codecs. Chrome decoded 59.85–59.99 fps and read all 1,133 observed timestamps. The publisher returned all 1,886 submissions in order. The initial measurement used fixed 1080p coordinates and missed the timestamp. These results are from the rerun after scaling the sample region to the decoded dimensions.

Separate regression gates covered the delayed VP9 pair, protected VP9, a stalled worker restart, alpha pairing, Spout, keyframe requests, recovery, dual streams, video control, Opus, audio conversion and sample clocks. Physical audio input stress was disabled. The slow-sender gate skipped because Spout frame counting was off.

## Recovery after an encoder pause

For each video-only session, a local harness suspended only the publisher's FFmpeg child after startup and then resumed it. The pauses exceeded the ordinary per-submission wait. The table shows median submission-to-packet times from 350 ms to 2.5 seconds after resuming and the last 80 pictures of each stream.

| 1080p60 codec | Pause | Baseline after resume | Revised after resume | Baseline final 80 | Revised final 80 |
| --- | ---: | ---: | ---: | ---: | ---: |
| AV1 | ~83 ms | 17.51 ms | 5.41 ms | 17.42 ms | 5.36 ms |
| VP9 | ~141 ms | 17.55 ms | 4.03 ms | 17.47 ms | 4.03 ms |

Each baseline trace ended one picture behind. The revised package returned all 759 AV1 and 825 VP9 pictures in order. The picture already in flight still took 91 ms for AV1 and 152 ms for VP9. The third packet after resuming was back to 5.5 and 4.3 ms respectively.

A second experiment slowed the child for a full minute by pausing it between output writes. Separate 30 and 60 fps streams ran concurrently. A local runner used lower expected throughput for those runs. All four sessions retained the requested codec. Across 6,906 submissions, every packet matched in order, the peak outstanding count was one, and Chrome reported zero packet loss and zero dropped frames. In a four-second window starting one second after release, output was back at target rate.

| Codec | Target fps | Throttled fps | Median delay during throttle | Median delay after release |
| --- | ---: | ---: | ---: | ---: |
| AV1 | 60 | 26.90 | 33.39 ms | 5.61 ms |
| VP9 | 60 | 26.92 | 33.11 ms | 4.12 ms |
| AV1 | 30 | 13.45 | 66.32 ms | 5.85 ms |
| VP9 | 30 | 13.45 | 67.69 ms | 4.22 ms |

This simulates a slow process. It does not measure a different CPU or a machine with every core saturated. If an encoder continually exceeds even the regular wait, queue limits and recovery still apply. A delayed picture can now be marked as pending. If FFmpeg exits during a wait, that exit may be observed on the next submission. The comparisons use packet timestamps.

## Profiling the tradeoff

For the isolated libaom comparison, the bundled FFmpeg encoded the same 180 frames of 1080p60 `testsrc2` at 12 Mb/s with a 30-frame GOP, realtime usage, CPU speed 8, row threading and zero lookahead. The timer ran from writing each frame to reading its complete IVF payload. Only one picture was in flight. The first frame was excluded from timing, leaving five periodic keyframes.

| Workers | Input | Tiles | Median ms | Median keyframe ms | FFmpeg CPU ms/frame |
| ---: | --- | --- | ---: | ---: | ---: |
| 4 | NV12 | Default | 9.51 | 41.14 | 20.05 |
| 4 | I420 | Default | 9.05 | 41.02 | 19.18 |
| 8 | I420 | Default | 9.47 | 41.26 | 21.27 |
| 8 | I420 | 4×2 | 6.80 | 26.10 | 19.10 |
| 8 | I420 | 4×4 | 5.57 | 18.26 | 19.10 |
| 8 | I420 | 8×4 | 5.14 | 17.78 | 21.53 |

Using 8×4 tiles saved another 0.48 ms per keyframe and cost about 13% more CPU time than 4×4. On a second, simpler motion sequence, the selected settings reduced the median keyframe time from 34.86 to 17.30 ms.

Tiling has a small compression cost on these clips. With planar input in both runs, switching from four workers and default tiling to eight workers and 4×4 tiles changed PSNR from 42.87 to 42.78 dB and SSIM from 0.99257 to 0.99247 at 12 Mb/s. At 4 Mb/s the corresponding values were 38.25 to 38.17 dB and 0.98209 to 0.98187. For the simpler sequence at 12 Mb/s the actual bitrate rose from 1,107 to 1,177 kb/s. These short clips do not establish universal quality or CPU impact.

## Repeating the video measurement

Use the [Windows loopback setup](windows-spout-latency-2026-12-23.md#repeating-the-video-measurement) with the extracted package and a matching Spout sender rate. For a longer comparison, extend the sender duration to cover both runs.

```powershell
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 60 --spout-sender=GCQA --timestamps --fps=60 "--cases=software.av1,software.vp9"
```

To check decoded colors, change the sender to `--pattern=color-bars` and replace `--timestamps` with `--color-bars` in the receiver command.

The runner now reports separate median delays for keyframes and inter frames, plus the worst keyframe time. `maxPending` counts submissions without a returned packet, including the current input. A peak of one means every submission returned before the next one. Use `pendingAtSubmitP95` to distinguish frequent queueing from a single spike. Check `frames.csv` for order and the final queue depth. The audio and overload experiments used separate local harnesses.

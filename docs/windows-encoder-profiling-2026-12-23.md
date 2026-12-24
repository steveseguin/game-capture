# Windows encoder delay and A/V sync, 2026-12-23

The [follow-up measurements](windows-encoder-followup-2026-12-23.md) cover the subsequent AMD, pixel conversion and Spout timing changes.

Across the 13 configurations that worked in both Windows packages, the median of their median submission-to-packet times fell from **25.3 to 9.2 ms**. Median source-to-display time fell from **95 to 73 ms**. Intel HEVC and AV1 had the largest improvements. Software HEVC also became usable with the bundled FFmpeg.

## WebRTC results

The baseline was commit `2650dec`. The final unsigned Release ZIP had SHA-256 `8b1a98f35c56bd0e303b9e0a96bacc788030f6161e99efcc0f48d9e5b83e4e84`. Both publishers ran from extracted packages on one Windows 11 PC. All values below are milliseconds. Packet time runs from submitting an input to getting the matching compressed picture back. Display time runs from the source's visible timestamp to Chrome's expected display time.

| Encoder | Baseline packet median | New packet median | New packet p95 | Baseline display median | New display median |
| --- | ---: | ---: | ---: | ---: | ---: |
| Auto, NVIDIA H.264 MFT | 19.89 | 5.68 | 6.72 | 85.5 | 75 |
| NVIDIA H.264 MFT | 19.83 | 6.43 | 7.22 | 89 | 72 |
| FFmpeg NVENC H.264 | 25.29 | 8.78 | 9.87 | 95 | 71 |
| FFmpeg NVENC HEVC | 25.43 | 9.04 | 10.33 | 89 | 74 |
| Intel QSV H.264 | 36.09 | 9.91 | 11.09 | 99 | 71 |
| Intel QSV HEVC | 119.43 | 9.28 | 11.08 | 186 | 62 |
| Intel QSV AV1 | 102.78 | 9.22 | 10.38 | 156 | 73 |
| AMD AMF H.264 | 52.79 | 25.25 | 26.31 | 125 | 91 |
| AMD AMF HEVC | 52.77 | 24.61 | 25.60 | 121 | 86 |
| AMD AMF AV1 | 24.96 | 25.45 | 26.53 | 96 | 84 |
| Software H.264 MFT | 5.12 | 5.32 | 5.86 | 71 | 64 |
| Software HEVC, Kvazaar | Failed to start | 10.46 | 11.95 | — | 70 |
| Software VP9, libvpx | 6.48 | 6.52 | 7.44 | 78 | 68 |
| Software AV1, libaom | 9.80 | 9.93 | 11.84 | 87 | 82 |

- The Spout source ran at 1920×1080 and 60 fps with a 12 Mbps target. Chrome received video plus six-channel Opus over local WebRTC. The baseline observation window was six seconds per configuration and the final window was eight seconds. The traces also include encoder startup. Short runs are sensitive to driver startup, source timing and browser scheduling.
- The GPUs were an NVIDIA TITAN RTX (32.0.16.1047), Intel Graphics (32.0.101.9261) and AMD RX 9060 XT (32.0.22042.14002). The TITAN could not encode AV1. No other encoder was counted as an NVIDIA AV1 success.
- All 14 final streams decoded at 59.24–60.33 fps. Chrome reported zero packet loss and zero dropped video frames. All returned packet timestamps matched submissions in order without gaps. AMF retained one last picture per stream at shutdown. Software AV1 still reached 43 ms at p99.
- Using the [same clock and marker method as the earlier comparison](windows-av-timing-2026-12-23.md), median audio lead across the 13 comparable configurations was 51 ms before and 22 ms after. Another candidate measured 37 ms. Software H.264 went from 11 to 22 ms in the final comparison. The measurement compares decoded audio delivery with expected video display. A temporary ASIO driver replayed a recording in 48-sample blocks at 48 kHz. All 57 final markers were contiguous within their runs, the driver reported no lost blocks and Chrome concealed 5,468 audio samples. Physical ASIO, screen and speaker latency remain unmeasured. No fixed audio offset was added.

### Repeated pictures

A decoder can report full frame rate while showing some pictures twice. Of 6,049 readable source timestamps in the final matrix, 55 repeated and none went backwards. Software HEVC accounted for 47 repeats in 426 observations, above the video runner's 10% limit. At 30 fps it exceeded the same limit once with 27 repeats in 147 observations. Other configurations also showed intermittent repeats in earlier runs.

Four additional software HEVC streams at each rate measured 1.4–3.3% repeats at 60 fps and 0.6–2.0% at 30 fps. The packet traces showed no duplicate or missing timestamps inside those streams. Spout sender frame counting was disabled on this host. Capture times occasionally coincided with sender updates, but the follow-up traces did not reproduce the large spikes or establish their cause. The repeat threshold is unchanged.

## What changed

Default low-latency, zero-B-frame H.264 and HEVC pipelines can now read each picture as soon as it finishes. The bundled FFmpeg writes picture sizes in an internal, video-only AVI pipe. The reader checks chunk lengths and removes the wrapper before transmission. Custom FFmpeg options and external FFmpeg builds retain raw Annex B framing. AV1 and VP9 continue using IVF.

In single-tier WebRTC, the publisher can return two packets in order after a delay. FFmpeg collection shares a deadline of three quarters of a frame, capped at 12 ms including conversion. Intel gets more time to initialize. The asynchronous Media Foundation path polls for up to half a frame, capped at 6 ms, and backs off when the second packet repeatedly fails to arrive. Direct Spout publishing timestamps the start of readback and leaves a smaller margin before encoding.

The bundled build lacked x265 and rejected `x265-params`. It already contained Kvazaar. The software HEVC path selects it when detected, disables reordering and repeats decoder headers at keyframes. In a separate FFmpeg rate-control check, 720p60 motion at targets of 1, 4 and 12 Mbps produced 1.11, 4.03 and 12.03 Mbps.

## Recovery and other outputs

- Suspending the publisher's FFmpeg child for about 24 ms exposed a persistent AMF H.264 delay increase from 25 to 36 ms. The revised collector waits for additional queued pictures beyond the one AMF normally holds. Across eight pauses in H.264, HEVC and AV1 streams, the medians in the one-second windows beginning 100 ms after resume were 25–26 ms. NVENC HEVC, QSV HEVC and software HEVC also recovered within a few packets in the preceding build.
- In live H.264 resolution changes from 1080p to 720p and back, Chrome decoded both transitions. The first live packets were keyframes. Transition gaps were 31 and 24 ms on FFmpeg NVENC and 30 and 25 ms on QSV.
- Local UDP MPEG-TS H.264 output decoded to 416, 382 and 418 distinct frames on NVENC, QSV and AMF respectively. Presentation timestamps increased throughout at the native 90 kHz clock. These output and resize runs preceded the final AMF recovery adjustment.

## Repeating the video check

Start the Spout helper on the same GPU as the packaged publisher. Run the second command from the repository root in another terminal with the executable and report paths set. Adjust the case list to match the available hardware. Each run covers every named case. Set both frame rates to 30 for 30 fps. The video-only runner checks the active encoder, decoded codec, timestamps, throughput and receiver drops. The audio measurements above used a separate fixture.

```powershell
spout_test_sender.exe --name=GCQA --pattern=timestamp --width=1920 --height=1080 --fps=60 --duration-ms=160000
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 5 --spout-sender=GCQA --timestamps --fps=60 --cases=nvenc.h264,ffmpeg_nvenc.h265,amf.h264,qsv.h265,qsv.av1,software.vp9,software.h265
```

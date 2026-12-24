# Windows encoder follow-up, 2026-12-23

This compares the [previous Windows package](windows-encoder-profiling-2026-12-23.md) from `bc931ad` with an extracted unsigned Windows Release package on the same Windows 11 machine. The comparison ZIP's SHA-256 is `f25f5f6f06221defe5b1c41b33e51af75f230be6642152fd4d0b6870d8757ef6`. The source was a timestamped Spout animation at 1080p60. The local Chrome receiver played video and six-channel Opus from a temporary ASIO fixture. The baseline observation window was eight seconds per mode. The new runs used 15 seconds for AMD and six seconds for the others. A final shutdown change was verified separately below.

## WebRTC measurements

Packet delay measures the time from submission to receiving the corresponding compressed picture, including conversion and any encoder queueing. Display delay measures source timestamp to Chrome's expected display time. All values are milliseconds. Each row is a separate stream.

| Encoder | Previous packet median | New packet median | New packet p95 | Previous display median | New display median |
| --- | ---: | ---: | ---: | ---: | ---: |
| Auto, NVIDIA H.264 MFT | 5.68 | 5.70 | 6.89 | 75 | 76 |
| NVIDIA H.264 MFT | 6.43 | 5.86 | 7.18 | 72 | 63 |
| FFmpeg NVENC H.264 | 8.78 | 6.78 | 7.19 | 71 | 64 |
| FFmpeg NVENC HEVC | 9.04 | 7.13 | 7.55 | 74 | 73 |
| Intel QSV H.264 | 9.91 | 7.88 | 8.54 | 71 | 65 |
| Intel QSV HEVC | 9.28 | 7.23 | 8.18 | 62 | 60 |
| Intel QSV AV1 | 9.22 | 7.25 | 7.83 | 73 | 61 |
| AMD AMF H.264 | 25.25 | 7.65 | 8.21 | 91 | 74 |
| AMD AMF HEVC | 24.61 | 6.91 | 7.50 | 86 | 69 |
| AMD AMF AV1 | 25.45 | 8.65 | 9.14 | 84 | 66 |
| Software H.264 MFT | 5.32 | 3.69 | 4.15 | 64 | 69 |
| Software HEVC | 10.46 | 8.15 | 9.12 | 70 | 71 |
| Software VP9 | 6.52 | 4.41 | 5.01 | 68 | 69 |
| Software AV1 | 9.93 | 7.82 | 9.56 | 82 | 80 |

Across these 14 configurations, the median of packet medians went from **9.25 to 7.18 ms**. The median of the display medians went from **72.5 to 69 ms**. Small differences can reflect startup, source timing and browser scheduling. Software AV1 still had a 40 ms packet p99. Median publisher CPU use across these runs fell from 2.88% to 2.39% of the machine. This excludes FFmpeg and Chrome.

Chrome decoded 59.12–60.32 fps without reported packet loss or dropped video frames. Each submitted timestamp matched a returned packet in order. Readable source timestamps repeated 9 times in 6,012 observations, down from 55 in 6,049. None went backwards.

Median audio lead across the configurations changed from 27.8 to 22.1 ms. The receiver matched 58 markers, with no gaps within a stream. The temporary driver reported no ASIO block drops. Chrome concealed 6,521 samples across the new streams and 5,468 across the baseline streams, which had different total durations. Audio lead measures decoded block delivery against expected video display. Physical ASIO devices, speakers and monitors were outside this comparison. The TITAN RTX could not encode AV1. These figures cover Windows only.

## Changes and checks

- **AMD.** The [FFmpeg AMF implementation](https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/amfenc.c#L563-L648) accounts for low-delay mode and the number of outstanding hardware surfaces separately. In 400-frame probes, requesting low delay on host input could look good for a second or two, then retain a picture again. Explicit D3D11 upload to the AMD adapter with one surface in flight kept the median below 8 ms for every probe interval. The packaged publisher now uses that path with bundled FFmpeg and default low-latency settings. It retries AMF with host input if setup or warm-up fails. Custom FFmpeg options retain the previous behavior.
- **Stalls.** In separate streams, pausing the FFmpeg child twice per AMD codec for 23–25 ms increased the first packet delay to as much as 37 ms. All six returned to normal by the third packet, with no missing or reordered packets. The publisher also passed 1080p30 Chrome runs on the three AMD codecs and software HEVC, with no repeated source timestamps at submission.
- **Conversion.** The Windows SSE2 path produced byte-identical NV12 and I420 compared with the scalar path at 360p, 720p, 1080p and 2160p. Smaller checks covered misalignment, odd sizes and scalar tails. A local 80-iteration benchmark measured 1080p NV12 at 0.56 ms versus 1.72 ms and 2160p at 2.60 ms versus 7.02 ms. The publisher retains the size of recycled buffers and writes a 1080p NV12 frame in one pipe call under normal conditions. The pipe quota and queue limits stay the same.

## Diagnosing repeated pictures

The loopback runner's `--timestamps` mode now reads the Spout timestamp before compression as well as in Chrome. Compare `repeatedCaptures`, `repeatedSubmissions` and `repeatedStamps` in each `stats.json`. The first two cover the publisher trace including startup. Chrome observes a shorter playback window. The counts cannot be subtracted to locate a single lost picture.

With Spout frame counting disabled, a temporary sender shifted its next deadline once to bring texture updates close to the measured read phase. Repeats appeared in the raw captures. For direct reads up to 1080p60 without a positive sender counter, the publisher now samples a staggered grid. Two or more repeats within a 16-frame window during otherwise frequent motion can delay the next read by 2 ms at most once per second. The hint never drops a frame, blocks a callback or initiates reconnection. No global Spout settings changed.

| Timed collision at 60 fps | Raw repeats before | Raw repeats after | Chrome repeats before | Chrome repeats after |
| --- | ---: | ---: | ---: | ---: |
| Software HEVC | 96/616 | 4/610 | 32/253 | 5/258 |
| Intel H.264 | 23/610 | 2/620 | 10/253 | 4/256 |
| FFmpeg NVENC HEVC | 105/609 | 3/612 | 34/252 | 4/254 |

These controlled runs used intermediate packages with the same conversion path. The initial timing varies between runs. Sparse sampling can miss small movements or mistake intentional holds for repeats. Static content and sources with a different frame rate can legitimately repeat.

## Other workflows

- In a copy of the package, a temporary FFmpeg wrapper deliberately refused the D3D11 path. The publisher retried AMF H.264 with host input. Chrome decoded 60.1 fps with no receiver drops or packet loss.
- A static source and a 30 fps source feeding 60 fps MPEG-TS output over local UDP did not trigger a phase adjustment. AMD, Intel and NVIDIA output decoded with increasing timestamps on the 30 fps source. With AMD H.264, the maximum absolute channel error at the eight color-bar centers was 2 out of 255 across seven samples after scaling 720p to 1080p.
- A final rebuild gave the writer sole ownership of FFmpeg's stdin pipe to prevent a close racing a pending write. Its unsigned ZIP SHA-256 is `80b75774b7ae8775bcbbf9775a699e9439fa9a9ca23d9a44d143ab1d7f55d35a`. During a UDP stream, FFmpeg's NVENC encoder process was suspended and left paused until publisher exit. The publisher exited successfully, retired the blocked child and left 261 decodable frames with increasing timestamps.
- The final rebuild passed six additional 1080p60 Chrome runs with deliberately close sender and capture timing. These covered AMD H.264, HEVC and AV1, Intel H.264, FFmpeg NVENC HEVC and software HEVC. The publisher counted 18 repeated captures in 3,726 readable timestamps. Chrome saw 26 repeats in 1,542 observations, with no reversed timestamps, reported packet loss or dropped frames.

# Windows Spout latency and sync, 2026-12-23

## What changed

- Spout can return a successful connection before it writes any pixels. The receiver now acknowledges size changes immediately, including when graphics initialization fails. It compares sender announcements with previous announcements and sizes the pixel buffer from the opened texture.
- The receiver retains its raw image. It copies into a reusable allocation for delivery, so alpha conversion cannot modify the raw image. Spout and Windows Graphics Capture share the one-spare-buffer implementation. The last reader returns the allocation, and frames held through a restart retain their own storage.
- On a compatible GPU, the first image is read directly. Direct readback continues through a pixel budget equivalent to 1080p120, including 1440p60 and 4K30. Repeatedly slow reads trigger buffering. Probes for recovery start after five seconds and back off to once per minute. The receiver skips unfilled buffers and associates returned pixels with the earlier read that produced them. CPU sharing uses the SDK's two staging textures.
- When a Spout picture is missing at the output deadline, publication can wake the Windows encoder immediately. Direct WebRTC follows the source with 100 µs of slack. After three fresh pictures in a row it can wait up to 40% of one interval, capped at 7 ms. Only the first quarter interval, capped at 4 ms, can shift the next deadline. A timeout keeps the output clock running. A queued picture older than one interval can be skipped if a newer one is already waiting.

## Packaged WebRTC comparison

Compared [the prior package](windows-encoder-followup-2026-12-23.md) from `7e81f5e` with the new unsigned Windows x64 Release ZIP, SHA-256 `809c9f90788f0bd12ec6a230f18f0b9db0032e665e6ac24b78bd5962ef979f38`. Both runs used the same Windows 11 host, timestamped 1080p60 Spout source, temporary six-channel ASIO fixture, Opus and local Chrome receiver. Each configuration had a six-second observation window in Chrome. The publisher trace also includes startup and shutdown. Spout frame counting was off for these runs.

A capture starts just before the texture read. Submission is the handoff to the encoder. Packet time is when the matching compressed picture returns. All three use the same monotonic clock. The browser measurement starts at the timestamp drawn by the source and ends at Chrome's expected display time. These are different starting points. Values below are milliseconds. The table uses medians except where marked p95. Publisher measurements use fresh submissions, excluding replays of a cached image. Each configuration contributes equally to the summary.

| Encoder | Old submit | New submit | New submit p95 | Old capture to packet | New capture to packet | Old display | New display |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| auto.h264 | 6.16 | 2.35 | 3.56 | 12.10 | 8.18 | 67 | 66 |
| nvenc.h264 | 6.20 | 2.28 | 3.03 | 12.36 | 8.09 | 69 | 60 |
| ffmpeg_nvenc.h264 | 6.84 | 2.27 | 4.74 | 13.64 | 9.22 | 77 | 59 |
| ffmpeg_nvenc.h265 | 6.16 | 2.28 | 3.53 | 13.28 | 9.51 | 72 | 65 |
| qsv.h264 | 6.15 | 2.34 | 3.92 | 13.99 | 10.32 | 70 | 66 |
| qsv.h265 | 6.93 | 2.26 | 3.71 | 14.14 | 9.75 | 73 | 55 |
| qsv.av1 | 6.15 | 2.38 | 4.00 | 13.40 | 9.84 | 67 | 64 |
| amf.h264 | 6.12 | 3.07 | 4.52 | 13.80 | 10.84 | 65 | 74 |
| amf.h265 | 6.17 | 2.41 | 7.62 | 13.15 | 9.55 | 63 | 70 |
| amf.av1 | 6.07 | 2.30 | 8.50 | 14.65 | 10.98 | 70 | 63 |
| software.h264 | 6.08 | 2.31 | 3.04 | 9.92 | 6.43 | 72 | 66 |
| software.h265 | 6.22 | 2.35 | 8.13 | 14.37 | 11.10 | 69 | 68 |
| software.vp9 | 6.20 | 2.51 | 3.85 | 10.70 | 7.04 | 70 | 69 |
| software.av1 | 6.55 | 2.54 | 17.21 | 14.85 | 11.03 | 84 | 68.5 |

The median time from read start to encoder submission went from **6.17 to 2.34 ms**, with p95 falling from 9.67 to 3.96 ms. The read and publication stage went from 3.70 to 1.89 ms. The wait after publication went from 2.48 to 0.33 ms. Capture to compressed packet went from **13.52 to 9.65 ms**. Submission to packet alone rose slightly from 7.14 to 7.27 ms. Software AV1 still had a 40.76 ms p99 in that stage.

Median publisher CPU use fell from 2.35% to 1.82% of the machine, excluding Chrome and FFmpeg. Median source to expected display time went from 70 to 66 ms. AMD H.264 and HEVC display times went up in this comparison despite earlier packets. Browser scheduling and the relative phase of the source and receiver affect these short measurements.

All 7,983 submissions produced matching packets in order. Cached submissions occurred 8 times in 8,010 baseline submissions and 8 times in 7,983 new submissions. An intermediate package with the tighter schedule and original grace period had 16 in 7,994. The final package retained the longer grace only on an established sequence of fresh captures. Chrome decoded 58.95–60.13 fps with zero reported video frame drops or packet loss. Among readable browser timestamps, one of 4,549 repeated, compared with seven of 4,556 before. None went backwards.

Median absolute video timestamp error relative to read start went from 0.145 to 0.132 ms. Measured median audio lead went from 26.6 to 21.9 ms. Chrome received six-channel Opus in all configurations and matched 43 audio markers in each comparison without gaps within a stream. It reported 5,026 concealed audio samples, down from 7,447. The [reported 40 ms NVENC HEVC lag](https://github.com/steveseguin/game-capture/issues/25) did not reproduce here. FFmpeg NVENC HEVC took 7.15 ms from submission to packet and H.264 took 6.86 ms. The respective display medians were 65 and 59 ms.

## Additional checks

- At 1080p30, AMD H.264 and software HEVC decoded in Chrome. Median read start to submission was 2.51 and 2.59 ms respectively. Both checks verified a readable first capture.
- A separate sender deliberately moved its updates close to the read deadline. Intel H.264, FFmpeg NVENC HEVC and AMD AV1 delivered 59.73–60.03 fps with no reported packet loss or receiver frame drops. The first captured timestamps were readable. Chrome observed 16 repeats out of 778 timestamps in this stress case. No timestamps went backwards.
- With `--fresh-frames`, NVIDIA H.264 and software VP9 decoded at 60.0 and 59.9 fps with six-channel Opus, in-order video packets and no receiver drops.
- For local MPEG-TS over UDP, AMD H.264 encoded at 1080p. The bundled FFmpeg decoded 1,247 frames with 1080p120 input, 625 with 1440p60, 312 with 4K30 and 627 with 4K60. Presentation timestamps increased throughout each stream. All four first captures had readable source timestamps. Two of 641 capture timestamps were unreadable later in the 4K60 run. The 4K60 receiver used buffered reads after the first picture. A separate trial of continuous direct 4K60 readback repeatedly exceeded the stall threshold.
- A 50 fps sender fed a 60 fps AMD H.264 stream. A local variant of the video runner allowed the expected repeats and checked the rate of distinct submitted timestamps. The publisher submitted 50.0 distinct pictures per second and Chrome decoded 59.88 fps without packet loss or dropped frames.
- Windows Graphics Capture streamed a moving Chromium window through a local Chunkcast relay with and without `--fresh-frames`. The NVIDIA H.264 MFT selected ARGB32 at 1080p60, exercising the shared readback cache. FFmpeg decoded 387 and 382 pictures respectively with visible changes. Software H.264 at 640×360 and 30 fps also decoded moving video in both modes.
- An intermediate package also streamed a static source and a 30 fps source at 60 fps over local UDP. The bundled FFmpeg decoded 415 and 412 pictures in order. Mean absolute pixel change on the static clip was below 0.001 on a 0–255 scale after downscaling.
- Release gates covered alpha pairing, frame lifetime across resize and restart, encoder recovery, Opus and sample clock arithmetic. The normal run skipped the opt-in physical input stress gate and the counter-dependent slow sender gate. For the latter, a separate build supplied frame counting and CPU-sharing settings in the SDK's settings reader and enabled the otherwise skipped check. Slow input, first image, resize and restart passed with direct reads and DX11 staging. These were separate gates. The application ZIP uses the stock SDK.

## Repeating the video measurement

On Windows, use the Release `spout_test_sender.exe` helper from the same build and an extracted application package. Use separate terminals and the same graphics adapter for both processes. The receiver uses Chrome, Playwright and local WebSocket signaling. The optional `--profile-cpu` switch also needs Python and psutil.

```powershell
spout_test_sender.exe --name=GCQA --pattern=timestamp --width=1920 --height=1080 --fps=60 --duration-ms=300000
```

```powershell
$cases = 'auto.h264,nvenc.h264,ffmpeg_nvenc.h264,ffmpeg_nvenc.h265,qsv.h264,qsv.h265,qsv.av1,amf.h264,amf.h265,amf.av1,software.h264,software.h265,software.vp9,software.av1'
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 6 --spout-sender=GCQA --timestamps --profile-cpu --fps=60 "--cases=$cases"
```

The checked-in runner exercises video only. Use the cases supported by the local machine. Each run writes `stats.json`, `frames.csv` and a publisher log. The runner checks the first picture for a readable timestamp. Compare `captureToPublishP50`, `publishToSubmitP50` and their p95 values. The stages are calculated separately, so the percentiles need not add up. `bufferedReadback` records whether the log reported any buffered or CPU staging path. The audio comparison used a separate local harness.

## Limits

- These short runs on a single Windows system cannot predict latency on a remote network. The ASIO fixture replays an existing recording. Audio lead compares decoded audio block delivery with expected video display. It excludes physical devices, speakers and monitors. This TITAN RTX cannot encode AV1.
- The Spout SDK can report a successful read after a texture lock miss. A long read alone cannot distinguish that from a successful slow copy. The receiver retains the previous raw image if the SDK leaves it untouched.
- With CPU sharing and a positive sender counter, the SDK needs a second distinct sender update to read back the first staging texture. A sender paused after one update may show no initial picture until it resumes.

# macOS 0.2.69 Beta 1 verification

Apple Silicon release, 29 November 2026. The app ZIP and corresponding source archive were downloaded from the public release and checked against SHA256SUMS. The tag points to `4affaf9c0a05dcb3d8e5f6b897ab81babfa0bf9e`. The app ZIP SHA-256 is `6878f27f98abdb8516711d50530651732c741ae0eeb1b755250ca4c1ee6b76f6`. [Release and downloads](https://github.com/steveseguin/game-capture/releases/tag/macos-v0.2.69-beta.1)

## Packaged workflows

On an Apple M1 running macOS 26.4.1, the packaged app published a premultiplied Syphon source at 640×360, 30 fps with VideoToolbox H.264. Chrome 158 opened the generated VDO.Ninja viewer link and recovered alpha values of 0, 85, 170 and 255 across four source bands. After a reload that discarded the first transparency announcement, the second announcement restored the same picture. OBS Studio 32.2.2 opened the identical URL in a Browser Source and displayed the moving foreground over black and white backdrops.

All six combinations below passed the same Chrome pixel, reload and OBS composition checks. Each OBS background showed five distinct frame identities. Each Chrome reload recovered on the second announcement.

| Capture source | VideoToolbox H.264 | x264 H.264 |
| --- | --- | --- |
| Transparent window | Pass | Pass |
| Straight-alpha Syphon | Pass | Pass |
| Premultiplied-alpha Syphon | Pass | Pass |

The native OBS receiver also received the separate mask from the extracted app. Two GUI Go Live/Stop cycles delivered 742 sampled frames with zero failed frame comparisons. Both cycles checked composition on black and white and confirmed that media stopped when the user clicked Stop.

The extracted app also passed the packaged startup workflow, including authenticated diagnostics, export, quit, and refusal of invalid window, camera and settings selections.

The first OBS run launched minimized and produced a blank Browser Source, including for a local color page. Relaunching OBS with its window visible rendered the local page and the published stream.

## Recorded A/V synchronization

The app captured a moving window and its application audio. Separate source and browser-receiver recordings provided matched flash and tone pulses. The target was at most 50 ms of additional absolute skew for every matched pulse. A negative median means that audio arrived earlier relative to video in the receiver recording. Each run lasted 30 seconds at 30 fps.

| Encoder and resolution | Matched pulses | Median additional skew | Worst absolute skew | Result |
| --- | ---: | ---: | ---: | --- |
| VideoToolbox 640×360, first run | 13 | −32 ms | 42.5 ms | Pass |
| VideoToolbox 640×360, second run | 13 | −18.5 ms | 42.5 ms | Pass |
| x264 640×360 | 12 | −38.5 ms | 52 ms | Exceeded target. Four silent 100 ms intervals at the receiver. |
| VideoToolbox 1280×720 | 13 | −46 ms | 117 ms | Exceeded target. No silent 100 ms intervals at the receiver. |

The app logged 147 dropped capture packets on the x264 run and 25 on the 720p run. A separate recording attempt exhausted local disk space and was excluded. These short runs do not establish long-run drift or physical display-to-speaker latency.

## Release checks and coverage

Apple accepted the notarization submission. The stapled app passed Gatekeeper after ZIP extraction. The source archive manifest matched all 16 packaged binaries. Minimum deployment target is macOS 14.2. This release was exercised on one M1 running macOS 26.4.1. [Earlier beta coverage, including the 14.8.9 VM and recorded-media timing](macos-0265-beta3-validation-2026-10-18.md)

## Follow-up on main

Core Audio used the audio delivery thread to enumerate processes and update the process tap every half-second. Those system calls could occupy the thread while real-time audio continued filling its eight-buffer queue. A signed follow-up build moved the process checks to a separate thread and kept the original capture timestamps. This build also stopped logging intentionally skipped video frames as send failures while a browser negotiates transparency.

| Follow-up recording | Matched pulses | Worst absolute additional skew | Capture packets dropped | Silent 100 ms intervals |
| --- | ---: | ---: | ---: | ---: |
| x264 360p30, 30 seconds | 13 | 25 ms | 0 | 0 |
| VideoToolbox 720p30, 30 seconds | 13 | 25 ms | 0 | 0 |
| VideoToolbox 360p30, 60 seconds | 28 | 57 ms | 6 | 0 |
| x264 360p30, 30 seconds, repeat | 13 | 58.5 ms | 0 | 0 |

The two runs above 50 ms keep the timing finding open. Chrome also recovered packed transparency after a missed announcement without generating the send-failure warning. In the signed GUI follow-up, a saved custom FFmpeg option produced the browser-alpha validation message. Clearing the field allowed Go Live. The Syphon preview exposed the selected playback mode through macOS accessibility. Chrome opened the displayed URL, rendered four distinct alpha levels and recovered after a missed announcement. Stop ended the stream. The public Beta 1 measurements appear in the preceding section.

# Windows video delay and A/V timing, 2026-12-23

The [earlier HEVC comparison](windows-nvenc-asio-validation-2026-12-23.md) covered video only. This follow-up measured both tracks on a local Windows 11 build 26200 machine with a TITAN RTX and driver 610.47. The publisher captured Spout2 at 1920×1080, 60 fps, 12,000 kbps. Chrome negotiated six-channel Opus at 48 kHz with the sender configured for 510 kbps. All runs used extracted, unsigned Windows Release packages and local WebRTC signaling.

## Measured A/V offset

The comparison starts at commit `4bb34d3`, which already includes `-delay 0` for HEVC. The default FFmpeg options field was empty. Each row represents a separate stream. The reference and final streams ran for 22 seconds of observation each. The intermediate candidate streams ran for 45 seconds each.

All timings are medians in milliseconds. A positive audio lead means that Chrome delivered the sound before the corresponding picture's expected display time.

| Package and FFmpeg NVENC codec | Capture to submission | Submission to packet | Source to expected display | Audio lead | Matched markers |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference H.264 | 24.4 | 52.6 | 152 | 96.4 | 11 |
| Candidate H.264 | 7.4 | 25.6 | 86 | 33.1 | 23 |
| Final H.264 | 7.4 | 25.4 | 89 | 37.5 | 11 |
| Reference HEVC | 28.7 | 36.1 | 134 | 91.4 | 11 |
| Candidate HEVC | 7.5 | 25.7 | 97 | 48.3 | 23 |
| Final HEVC | 7.5 | 25.9 | 97 | 60.6 | 11 |

The H.264 reference retained three inputs in the encoder. Earlier H.264 runs retained two and measured about 36 ms. The candidate retained one input on both codecs. Startup timing varies, so a single run cannot establish a fixed improvement. Both candidate runs decoded at 60 fps with no reported packet loss, dropped video frames or gaps between audio markers. Chrome concealed 480 audio samples during the HEVC run and none during H.264. Neither ASIO run dropped input blocks.

Both final runs decoded at 60 fps with no missing markers, ASIO drops, receiver packet loss or dropped video frames. Chrome concealed 976 audio samples on H.264 and none on HEVC. The median absolute capture-to-presentation timestamp error was 0.15 ms on both codecs. A separate 25-second comparison before the cached-frame fix measured 58.6 ms and 60.0 ms audio lead respectively. Browser scheduling and buffering vary between sessions.

### Measurement method

The Spout sender encoded its local wall time into each picture before sending it. A temporary ASIO driver replayed an existing six-channel recording with a recurring level dip every two seconds and logged the start time of the first sample. The driver registration was removed after each run.

Chrome read the time from complementary patches in the received picture using `requestVideoFrameCallback`. It also logged the arrival of decoded 10 ms audio blocks with `MediaStreamTrackProcessor`. For each dip, the analysis paired its delivery delay with the median video delay from pictures stamped within 200 ms of the same source instant. The table reports the median of those differences.

The result includes sender buffering and browser scheduling. It excludes physical screen and speaker latency. Chrome's audio and video `estimatedPlayoutTimestamp` values alone missed much of the measured difference. The results do not justify applying a fixed offset to other sources or receivers.

## Changes to the publisher

- Spout reads the current texture directly on supported configurations up to 1080p60. It restores buffered reads if the size or rate increases beyond that range or readback repeatedly takes over a third of the frame interval. A sender can still buffer frames before Game Capture receives them.
- Direct Spout publishing follows the incoming frame phase to avoid retaining a queue filled during startup. Windows window capture and Spout use the same smoothed capture clock as macOS. Repeated pictures keep advancing on the output clock. The median absolute difference between Spout capture time and outgoing presentation time was 0.16 ms in each candidate run.
- Single-tier WebRTC publishing with the default low-latency FFmpeg NVENC H.264 or HEVC settings checks for the previous picture's delimiter within half a frame, capped at 8 ms including conversion. If two packets are available after a delay, both are sent in order. Custom FFmpeg options, dual-track alpha, packed alpha and external destinations keep their existing collection paths.
- The ASIO worker drains incoming blocks immediately. The preallocated queue now holds 32 blocks at 48 frames per callback and 48 kHz, up from eight. It scales between eight and 64 blocks according to the callback rate. After an overrun, the sample clock advances by the duration of known missing blocks, capped at capture time. PCM also starts a fresh packet after a one-block gap.

## Five-minute HEVC runs

With the video changes alone, Chrome decoded 60.01 fps and matched all 150 audio markers. The median audio lead across the five minutes was 47.9 ms, but the minute-by-minute medians were 48, 40, 39, 76 and 82 ms. The publisher took about 33 ms from video presentation timestamp to packet throughout. Chrome's video jitter buffer grew from about 7 ms to 42 ms after the third minute.

The ASIO log showed 25 dropped 1 ms blocks. Relative to the known audio markers, the receiver's audio RTP timestamps stepped earlier by about 20 ms. The publisher previously ignored any capture clock error below 50 ms, including known missing samples. The timestamp step is significant even though it does not by itself explain the full change in browser buffering.

With the ASIO changes, the publisher accepted all 305,150 callbacks. Chrome matched all 150 markers and decoded 60.02 fps. The audio RTP timestamp relative to the reference marker stayed constant to the 10 ms measurement resolution across all 30 ten-second windows. The browser's video jitter buffer averaged about 7 ms in each minute. There was no reported packet loss or dropped video, and Chrome concealed 480 audio samples.

The second run had a higher overall median audio lead of 56.7 ms and a lower 95th percentile of 73.2 ms, down from 83.7 ms. The minute medians were 71, 57, 58, 49 and 47 ms. These runs demonstrate that the sample clock can stay aligned while the observed gap still varies. They do not establish a universal delay setting.

### ASIO overrun recovery

The local driver requested a one-off sleep on the ASIO worker about 6.5 seconds after starting capture. The callback thread continued delivering one block per millisecond. Windows can resume a sleeping thread later than requested.

| Worker sleep | ASIO blocks dropped | Audio RTP timing at the recurring markers |
| --- | ---: | --- |
| 20 ms before the audio changes | 22 | About 20 ms earlier for the remainder of the stream |
| 20 ms with the audio changes | 0 | No step |
| 50 ms with the audio changes | 30 | Within one 10 ms observation block of the initial timing |

All three streams negotiated six-channel Opus and HEVC. Correcting the timestamps cannot recover missing audio. Chrome reported 960 concealed samples in the second run and 3,840 in the third. Even a queue that absorbs the stall can deliver a packet too late for the receiver.

With the same requested 50 ms stall and stereo L16 at 32 kHz, the driver lost 32 input blocks. Chrome matched all seven markers and their RTP timing stayed within 4 ms of its original value. Chrome reported 2,688 concealed samples.

## Joining a slow window capture

Windows Graphics Capture delivered about 10 distinct pictures per second on this display. With the output running at 60 fps, the first frame after a viewer joined could be a cached picture. Using its age to initialize the video clock caused the timestamps of new pictures to run early. The clock now ignores cached frames even on the first slot.

The median absolute timestamp error for fresh pictures fell from 59.1 to 3.7 ms with Auto and from 59.4 to 3.9 ms with explicit NVIDIA Media Foundation. Both final streams had ordered packets and zero packet loss. This verifies held-frame timing. Full-rate window motion remains unverified on this display.

## Live resolution changes

The package with the video changes switched H.264 from 1080p60 to 720p60 and back while sending six-channel audio. Chrome decoded both new sizes. The first packet after each change was a verified keyframe from a newly submitted live input. Preparation frames stayed out of the stream. Each retired encoder left one unfinished input at the switch. Packet gaps were 48.4 and 41.4 ms. Median submission-to-packet times after the changes were 27.2 and 25.5 ms. Chrome reported no dropped video frames or packet loss.

## Repeating the video measurement

Build the `spout_test_sender` target. Run it and the packaged publisher on the same NVIDIA GPU. Start the sender in one terminal and use the loopback runner from the repository root in another. Set `$exe` to the extracted application and `$reports` to an output directory.

```powershell
.\native-qt\build\bin\spout_test_sender.exe --name=GCQA --pattern=timestamp --width=1920 --height=1080 --fps=60 --duration-ms=120000
```

```powershell
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 2 4 --spout-sender=GCQA --timestamps
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 4 --spout-sender=GCQA --timestamps --ffmpeg-h264
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 4 --spout-sender=GCQA --timestamps --hevc
```

The runner checks packet order, timestamps, capture cadence, decoded frame rate and the selected hardware path. It reports source age for sampled pictures. It does not open an audio device. Repeating the six-channel comparison also requires a synchronized audio reference and receiver-side audio measurements.

One Auto run hit NVIDIA Media Foundation input backpressure and failed with three missing submissions. A complete repeat passed Auto, explicit NVIDIA Media Foundation, FFmpeg H.264 and FFmpeg HEVC with no missing submissions, reversed timestamps or packet loss. Median source-to-display estimates in the repeat were 93, 93, 100 and 90 ms respectively. The occasional Media Foundation rejection remains unresolved.

## Package identity

| Artifact | SHA-256 |
| --- | --- |
| Reference executable | `1bee04f70a39948bcaa73e6f37488e501997d72aa3e79299ed18344b53789a14` |
| A/V comparison candidate executable | `c26688e6de38dd24fd0306f6740ed319810c5495e7a2f8835cff4b0597948f0f` |
| Video changes including pending-output status during replacement | `86e597842b21d229769ac4356d3950a10af05965c368276d7e0559d33aadb4ec` |
| With ASIO changes, before the PCM adjustment | `4ea96366ac828b53923355c39d9a251cd9bc43d6d917b3337488ebf71fd260f5` |
| With PCM adjustment, used for forced overruns | `dd0cae94216d5e534e24a53fb18bbd891a4290e7ddbb703d943f80637ae085ce` |
| Final Windows executable | `6c6741ab589b7cd4eb301498153accb4e56cc07b20bb8b8e5f91fdb4a309cda1` |
| Final local ZIP | `a6479b312b59806effd6275f914b33409915ae26cb7b96636ca4431497f3e9b5` |

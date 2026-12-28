# Windows follow-up after 0.2.71

These are local Windows x64 Release builds staged with the packaged runtime, Qt plugins and bundled FFmpeg. They retain the 0.2.71 version number. No public release was made. The local WebRTC receiver was Chrome on the same machine, with host ICE and loopback signaling. The console display was 1600×900 at 60 Hz on Intel graphics. The encoder was a TITAN RTX.

## Follow-up review

On Windows, the packaged GUI reproduced an unwanted switch to the default microphone after choosing **No audio** in Camera mode and returning to Window. The corrected build retained **No microphone** across restart and the switch back. The local stream check reported audio off at 59.9 fps. A one-input ASIO fixture showed equal stereo meters after Reset and reopening the dialog.

Four audio-only Chunkcast runs used a local relay and a synthetic six-input ASIO interface. Each yielded 268,488 decoded mono samples. With a legacy added microphone, game/mic gains of 100/0 produced silence and 0/100 produced a peak of 8,062 in signed 16-bit PCM. A legacy explicit primary mic at 0/100 remained silent after migration. Starting on VDO.Ninja at 0/99 and switching to Chunkcast also produced silence.

For H.264 Auto, a local copy of the active NVENC helper was stopped and made unavailable for restart. The original Chrome receiver stalled at 33 decoded frames. With recovery enabled, the same session switched to H264 Encoder MFT and the decoded count advanced from 31 before the interruption to 126 after four seconds and 298 after ten. A repeat on the final build advanced from 32 to 150 and 336 frames. Both recovery runs failed the uninterrupted-stream check for missing frames. In each run the only two unmatched submissions were at the forced stop, and the output timestamps remained strictly increasing. The final run had a 335 ms maximum packet gap. A normal Auto comparison had zero unmatched submissions and zero receiver drops. With NVIDIA explicitly selected, losing the helper instead produced one fatal runtime message and exit code 3, as expected for an unavailable required encoder. This exercise simulated a missing helper. A GPU driver reset remains unverified.

The DirectShow OBS virtual camera also ran at 640x480 output. Rows sampled in Chrome were black at 10, 50, 435 and 465 pixels from the top and contained picture at 75, 240 and 410, consistent with fitting widescreen video into a 4:3 frame.

## Live source switching and repeated encoder failures

With a saved Window preference of **No audio**, browsing from Spout to Window during an audio-only Chunkcast broadcast previously cleared the mic controls and disabled Mute. A local receiver still decoded a peak of 7,968 in the last second. With the fix, a six-input synthetic ASIO driver remained selected and Mute stayed available through refresh, browsing and the confirmed switch. The driver entry was temporarily removed during refresh. The physical interface remained untested.

The packaged GUI opened an older mic-only configuration with the additional mic flag off. With mono and six-channel preferences in separate runs, **Stereo inputs** allowed routing device inputs 3 and 4. The receiver decoded 500 and 600 Hz before and after switching. A separate stereo decode confirmed 500 Hz on the left and 600 Hz on the right before and after switching. Both channels were silent for the final two seconds after Mute.

For H.264 Auto, stopping the active helper three times while allowing each restart to succeed previously left the same helper selected. The revised build switched to software H.264 on the third failure. Chrome's decoded count advanced from 32 to 131 and then 318. The uninterrupted-stream assertion failed as expected with eight missing submissions clustered at the three interruptions. Output timestamps stayed ordered and the largest packet gap was 737 ms. This checks recovery and does not establish glitch-free playback.

The OBS DirectShow device advertised 1280x720 at 30 fps. A request for 640x480 at 30 fps was rejected. The packaged app retried at the default mode and Chrome received the letterboxed 640x480 image. Physical camera negotiation remains unverified.

## Chunkcast and encoder recovery follow-up

These runs used the Windows Release executable with packaged dependencies, synthetic sources and local receivers. The encoder interruptions targeted a temporary copy of FFmpeg.

- **Spout selection.** During a Chunkcast stream, closing the proposed sender before clicking **Switch source** restored the original video but previously saved the missing sender. After the fix, restarting the app selected the original sender following rollback and the new sender following a successful switch. Both runs decoded 500 Hz on the left and 600 Hz on the right from mapped ASIO inputs 3 and 4. Both ended with silence after Mute.
- **Audio-only recovery.** With a registered but unavailable synthetic ASIO driver, the old publisher dropped a healthy relay after 20 seconds. A first pass at silence generation kept the connection alive but lost about six seconds of audio during a 170-second outage with several scheduling delays. The revised sender can catch up by up to two seconds. Longer suspensions can still leave gaps. With three forced 1.25-second publisher pauses, a repeat run delivered 424 audio clusters (169.6 seconds) plus the initial header before the driver returned at 170 seconds. The first 160 decoded seconds were silent and the final two seconds had a peak of 8,233 in signed 16-bit PCM. The relay stayed connected throughout.
- **Midstream audio loss.** After seven seconds of real input from the synthetic driver, the interface went offline. The relay disconnected four seconds later. The first segment decoded from tone to silence and the second from silence to tone after the driver returned. Both segments used the same room.
- **Video fallback.** Three NVENC interruptions previously caused Chunkcast to exit with a video configuration error when software H.264 took over. The local relay now received two decodable MP4 segments for one room. A separate run with the Chunkcast server and watch page kept the same Chrome page open. Its presented frame count increased from 42 before the interruptions to 518 sixteen seconds after the third interruption. The player can pause during recovery. In another run, disconnecting the relay at the third interruption produced two decodable segments with 140 and 267 frames in the same room.
- **Transparency.** With a receiver advertising dual-track support, Chrome decoded 26 frames each of H.264 color and VP9 alpha before the three interruptions. Both counters reached 311 eight seconds after the third interruption.
- **HEVC.** With hardware decoding enabled in Chrome, removing the temporary encoder after startup previously left the receiver stuck at 33 frames. With the fix, Auto tried the other HEVC options. With the helper still unavailable, both Auto and explicit NVENC reported the failure and exited with code 3. The local TITAN RTX could not exercise hardware AV1 encoding.

## Repeated audio interruptions

A local Chunkcast relay received audio-only streams from the packaged Windows app. The synthetic ASIO driver supplied stereo tones in 10 ms blocks. The previous sender waited 250 ms before sending silence and omitted that waiting time from the audio timeline on every outage.

- Nine device interruptions during roughly 46 seconds of broadcasting produced 44.0 seconds of decoded audio before the fix and 45.6 seconds afterward. Each stream used one relay connection. The sender publishes complete 400 ms clusters, so the final partial cluster can be missing at shutdown.
- With 120 ms of samples omitted every second, the first attempt at a fix still produced only 20.8 seconds in a 24-second stream. Accounting for short gaps brought that to 23.6 seconds. Separate runs with 40 ms and 120 ms omissions each delivered 13.2 seconds over about 13.5 seconds with no unexpected driver drops.
- The publisher gives late callbacks 5 ms to join the batch when it detects a possible gap. It counts samples already received and pads missing time in 20 ms steps. It keeps the two-second catch-up limit. A 65 ms delay once per second followed by a burst of queued samples produced no silent stretches and no dropped blocks. With 120 ms bursts, the ASIO queue sometimes dropped blocks before the publisher saw them.

## Microphone timing during playback changes

The Windows package sent a synthetic ASIO microphone to a local Chunkcast relay. FFmpeg decoded the received audio. The physical Focusrite was disconnected.

- With system playback starting and stopping five times, the old mixer left 210–240 ms gaps in the tone at playback stops. That run also logged 23 dropped driver blocks. The revised mixer gives loopback 50 ms to resume, then sends the queued microphone samples in order. Three runs had zero dropped blocks and no gaps longer than 20 ms. Brief 10–20 ms dips remained, mostly when playback started.
- Omitting a 10 ms callback every 200 ms previously delayed the 16-second mark to 16.64 seconds. With accumulated missing time padded in 20 ms steps, the relay reached that mark in 16.03–16.08 seconds across three runs. The change keeps time by inserting silence. It cannot restore missing speech.
- The jitter control delayed callbacks by 12 ms and delivered every sample. The final run decoded 18.39 seconds of tone with no silent intervals. An earlier run had one 20 ms dip.
- With 16,384 frames per callback at 44.1 kHz and no system playback, the old 250 ms queue cap cut off part of each 372 ms block. The relay decoded 4.01 seconds of silence in 13.19 seconds of audio. Keeping whole blocks fixed the truncation, but cycling system playback could still produce gaps up to 210 ms and extend a 23-second stream to 23.59 seconds.
- In this earlier build, the ASIO worker delivered blocks longer than 50 ms in approximately 10 ms slices using the driver callback time and sample offsets. The large-block run with playback changes decoded 22.79 seconds in 23 seconds with a longest dip of 20 ms. A repeat on the final executable yielded the same duration and a longest dip of 30 ms. The microphone-only run decoded 13.19 seconds with no silent stretches. Large hardware buffers still delay the microphone.
- In the packaged GUI, clicking **Mute** for 3.61 seconds with the same 372 ms input blocks produced 3.96 seconds of silence between tones. **Unmute** now excludes timestamped samples captured before the click, including slices waiting in the worker.
- With the microphone offline, the relay disconnected twice. All three segments used the same room. The first decoded from tone to silence, the second stayed silent and the third went from silence back to tone after the driver returned.
- In a separate local WebRTC session, Chrome received 792,480 audio samples and decoded 496 video frames during 16.5 seconds with four playback cycles. Chrome reported zero lost audio packets and 1,440 concealed samples. Its audio energy counter stayed at zero, so a Web Audio analyser checked the decoded waveform directly. It detected signal in 177 of 178 observations across the session. On the final executable, the same scenario yielded 792,960 received audio samples, 495 decoded video frames, zero audio packet loss, zero concealed samples and signal in 176 of 177 observations.

## Repeated playback starts with a live microphone

The packaged Windows app mixed a synthetic ASIO microphone with the default system output. A local Chunkcast relay measured elapsed time from connection to each complete 400 ms audio cluster. FFmpeg decoded the received stream. Each run started and stopped playback 48 times in about 23 seconds. These measurements describe the sender timeline.

At `6d656f0`, the relay received 24.4 seconds of media in 23.109 seconds with zero ASIO drops. The decoded microphone tone had 880 ms of dips in total. Each restart sent some playback separately from the microphone. Emptying the microphone queue at every pause let the extra time accumulate.

At `79c7e3a`, the mixer kept up to 40 ms of queued microphone audio when playback went idle. A microphone callback gap over 40 ms could increase that target to the observed interval plus 30 ms, capped at 140 ms. The higher target lasted until a gap over 250 ms or a capture reset. This could add microphone delay. A disconnected input can lose its buffered tail. Mute silences queued samples and keeps their timing. The ASIO delivery worker now paces blocks over 20 ms in roughly 10 ms slices.

The ASIO ring now aims for 128 ms of space for callbacks that arrive together. The worker still drains it immediately. A 48 kHz device with 480 frames per block has 16 slots, up from eight. The 64-slot cap means very short buffers can still overflow in a 100 ms stall. The maximum ring allocation remains 32 MiB.

The following runs used the new mixer with the original ring capacity.

| Synthetic microphone input | Elapsed seconds at 24.4 s of media | Observations |
|---|---:|---|
| 480 frames at 48 kHz | 24.422 | All 48 playback bursts detected at 1,300 Hz. One 20 ms dip in the 300 Hz mic tone. |
| 2,048 frames at 44.1 kHz | 24.407 | One 10 ms mic dip. Without pacing these blocks, the same checkpoint arrived at 24.015 s. |
| Omit 10 ms every 200 ms | 24.453 | The lost input left gaps of 10–30 ms. |
| Deliver 10 ms of audio every 10.07 ms | 24.421 | The slow clock left 110 ms of dips in total. |
| Delay 100 ms each second, then catch up | 24.407 | The driver queue dropped 22 blocks. The longest mic dip was 90 ms. |

With the larger ring and normal 10 ms callbacks, the 24.4-second mark arrived in 24.391 seconds. All 48 playback bursts were present. Three dips in the mic tone totaled 40 ms.

With the larger ring, both 100 ms stall runs had zero driver drops. Microphone-only output decoded to 18.39 seconds with no silent spans. With 48 playback restarts, the 24.4-second mark arrived at 24.250 seconds. The microphone signal dipped for 120 ms at the first restart, then for 10 ms and 30 ms. Extra capacity preserves late samples but cannot mix them into playback that has already been sent.

In the packaged GUI, muting during idle and during playback produced 1.65 and 1.49 seconds of microphone silence. All four playback bursts remained in the received audio. In the separate local Chrome WebRTC run with four playback cycles, the receiver counted 792,480 audio samples and 496 decoded video frames in 16.5 seconds, with zero lost audio packets and zero concealed samples.

## Microphone delay after a stall

A separate Windows run measured microphone delay inside the received audio. The synthetic ASIO device sent a 700 Hz marker every second on its second channel. A local Chunkcast relay collected the stream and FFmpeg decoded both channels. Marker offsets use 10 ms windows on the media timeline. They exclude network and speaker latency.

At `79c7e3a`, a single 100 ms callback stall before system playback started left later markers 120 ms behind schedule. Without the stall they were 10 ms behind. The overall stream duration was similar in both cases.

The mixer now increases the reserve only when both the microphone interval and the playback sent during it exceed 40 ms. It uses that playback duration plus 30 ms, up to 240 ms. When playback resumes during a stall, the mixer uses queued mic samples for the preceding idle interval. The mixer checks for contiguous timestamps within an active playback interval. It forgets that timestamp when the microphone takes over because Windows can resume with consecutive timestamps after a real pause. After three seconds without another qualifying stall, the mixer can shorten the extra reserve if the whole queue is below about -90 dBFS. Continuous speech or background noise can keep that delay in place. A mic gap over 250 ms still clears stale samples.

On the final Windows build, the pre-playback stall left the same 10 ms marker offset as the uninterrupted run. With a 100 ms stall during playback, markers reached 110 ms behind. After 700 ms of intentional microphone silence, markers returned to 40–50 ms behind. Both runs retained all 28 playback bursts.

A second fixture delivered 360 frames at 48 kHz every 7.5 ms. It stalled for 200 ms every 900 ms, then delivered its backlog. With 18 system playback starts, the relay reached 16.4 seconds of media in 15.110 seconds before the fix and 16.422 seconds afterward. Microphone dips totaled 1.51 seconds before and 210 ms after. Neither run dropped ASIO blocks. The receiver detected all 18 playback tones in the revised build.

When alternate playback starts came late in the stall, comparing playback timestamps across idle intervals left 1.46 seconds of microphone dips. Clearing the old timestamp on microphone takeover reduced that to 200 ms, including 190 ms at the first interruption. All 18 playback tones remained.

With this build, the packaged GUI mute controls produced microphone silences of 1.66 and 1.49 seconds while all four system playback bursts remained audible in the decoded signal. In a separate 16.5-second local WebRTC run, Chrome received 792,480 audio samples and decoded 495 video frames. It reported zero lost audio packets and zero concealed samples. The waveform analyser detected signal in 176 of 177 observations across the session.

## Microphone delay with background noise

At `d56808b`, the extra microphone buffer could persist after a single stall. The silence detector required every queued sample to be below roughly -90 dBFS. In a packaged Windows run with 28 playback starts, a 100 ms stall and 700 ms of low-level hiss, microphone markers stayed 130 ms late. A separate 280 ms interruption during continuous playback left them 210 ms late. Neither ASIO run dropped blocks.

After three seconds without another qualifying stall, the mixer now reads 201 microphone frames per 200 output frames while the queue exceeds the normal 40 ms reserve. It shares one interpolation position across channels. A brief dip eases the position back to a whole sample. Recovery ends after a second at or below the normal reserve. Digital silence still permits immediate trimming after the three-second wait.

This removes about 5 ms of backlog per second. The temporary 0.5% speed increase raises pitch by about nine cents and linear interpolation can soften high frequencies. Repeated stalls can postpone recovery. The playback samples and number of output frames stay unchanged during catch-up.

For the packaged reruns, a synthetic 48 kHz ASIO source sent 480-frame blocks. A local Chunkcast receiver decoded the stream and measured 700 Hz microphone markers in 10 ms windows against the media timeline. These offsets include startup timing and are not measurements of device-to-listener latency. With a 100 ms interruption followed by two shorter pauses during recovery, the offset fell from 100 ms to 20 ms. The receiver got 32.4 seconds of media in 32.422 seconds. A separate run with 53 playback restarts retained every playback tone while the marker offset went from 120 ms to 20 ms. Both runs finished without dropped ASIO blocks.

In the uninterrupted control, the left-channel tone measured 300 Hz at both 8 and 24 seconds and marker offsets settled at 10 ms. With a 100 ms stall and a quiet tone in place of the hiss, the same 300 Hz input measured 301.5 Hz at 8 seconds and 300 Hz at 24 seconds. In a separate run, the receiver detected the quiet 900 Hz tone (about -56 dBFS peak) in 69 ten-millisecond windows during the 700 ms passage.

The driver also simulated a 280 ms stall during continuous playback. Releasing the backlog all at once exceeded the ASIO queue capacity of 16 blocks in this run. The queue dropped nine blocks. Marker offsets still fell from 180 ms to 20 ms. With 1 ms pauses between returning callbacks, the same stall produced zero dropped blocks and marker offsets fell from 220 ms to 20 ms. The initial 280 ms audio gap remained in both recordings. Catch-up shortens the remaining delay but cannot recover discarded audio.

In the packaged GUI, muting the microphone during idle and active playback produced 1.72 and 1.51 seconds of microphone silence respectively. All four system playback bursts remained in the decoded stream. During a separate 16.5-second local WebRTC measurement, Chrome received another 792,480 audio samples and decoded 495 video frames. The lost audio packet counter stayed at zero. The concealed sample counter stayed at its initial value of 960. The waveform analyser detected signal in 177 of 178 observations.

## ASIO callbacks delivered in a batch

On Windows at `84f8530`, a synthetic 48 kHz input held 280 ms of audio and then delivered 29 ten-millisecond blocks back to back. Each block had a different right-channel tone from 1 to 6.6 kHz. The local Chunkcast receiver decoded only 24 tones when mixing with playback, despite zero ASIO drops. The mixer had discarded the first five. With the mic alone all 29 survived, but the output had already inserted 260 ms of silence. The microphone markers shifted by that amount for the remainder of the stream.

The ASIO ring now targets 320 ms, subject to the existing memory bound and a 512-block limit. The capture worker looks for a rapid second callback before assigning earlier timestamps to queued audio. It allows up to 35 ms for a split return, with a shorter wait near the output deadline. Normal callbacks skip this wait. The mixer retains the returning backlog through a playback pause. Once audio is flowing, audio-only Chunkcast and the FFmpeg video output wait 350 ms before filling an ongoing outage, up from 250 ms. A genuine outage can therefore take another 100 ms to trigger silence.

In the packaged app, returning ten blocks, waiting 20 ms and returning the rest previously inserted 200 ms of silence. The revised worker retained all 29 tones with no marker shift. A separate run with 1 ms blocks retained all 29 tones across the same 280 ms stall and dropped zero of 11,301 callbacks. With a 310 ms interruption and only 190 ms of backlog returned, the receiver measured the expected 120 ms of silence. When no backlog returned from a 280 ms interruption, 280 ms of silence remained.

A local video stream with a Spout sender and the microphone as primary audio decoded 404 frames and all 29 tones. The offset of the one-second microphone markers stayed constant across the stall. The audio-only microphone stream also showed no marker shift. In the mixed run where system playback stopped before recovery began, all 29 tones survived and 8.4 seconds of audio arrived in 8.422 seconds. With continuous playback, the receiver got 60.4 seconds of media in 60.391 seconds. The mixer retained all 29 tones and the offset fell from 300 ms to 40 ms. The initial 280 ms interruption remained audible because system playback had already been sent.

These offsets measure continuity in decoded media. They do not measure absolute device latency. All the above final runs used a synthetic driver and recorded zero dropped ASIO callbacks. Earlier runs with unrelated host interruptions longer than 500 ms sometimes overflowed the ring. Longer interruptions, scheduling delays and devices with unusually high sample rates can exceed the recovery window.

## Audio selection and routing

For [#34](https://github.com/steveseguin/game-capture/issues/34) and [#32](https://github.com/steveseguin/game-capture/issues/32), the GUI started with the old combination of a saved input, enabled microphone and primary source set to none. It showed the selected microphone as primary. Clearing the device, choosing the default input, then switching to the named interface kept the source selector in sync. Choosing **No audio** cleared the device and persisted the disabled state.

The packaged routing dialog opened a temporary six-input ASIO driver. Named inputs, live meters and the saved routes survived the following checks in separate settings directories.

| Mode | Route after restart | Meter readings before stopping preview |
|---|---|---|
| Mono | 2 | 47 |
| Stereo | 2, 1 | 47, 47 |
| Six channels | 2, 1, None, None, 1, 2 | 47, 47, 0, 0, 47, 47 |

Selecting None zeroed the meter and restoring a channel brought it back. Stopping preview cleared the meters. To repeat, run `native-qt/e2e/windows-input-routing.py` with `--publisher`, `--reports`, `--device` and `--channels 1`, `2` or `6`. Use an isolated desktop and a known signal on the first two inputs for `--expect-signal`.

Reopening the saved **No audio** settings with a named Spout sender and using **Test stream** returned **Audio off** and 59.9 decoded fps. The publisher logged that capture was disabled and never opened a microphone.

For [#33](https://github.com/steveseguin/game-capture/issues/33), an earlier candidate used a local ASIO fixture with six distinct 300–800 Hz tones at 48 kHz. The publisher started with the driver unavailable. Chrome received no audio packets until the fixture came online. Chrome with stereo negotiated decoded 800 Hz on the left and 600 Hz on the right using map 6,4. The fixture then requested a reset and became unavailable again. The packet count held at 1,350 across 9.5 seconds of the outage. The driver reopened about 14.8 seconds after the reset, and both tones returned to the correct sides in the same session. The two active periods logged 675 and 3,138 callbacks with no dropped blocks. A separate mono run mapped input 3 and decoded 500 Hz on both sides. With the final retry timing, the same check passed again. The second reopen took 12.8 seconds from reset, including 11.5 seconds of forced absence. The two periods had 703 and 3,350 callbacks and no dropped blocks. The temporary driver registration was removed after each run.

This exercises driver open failures and reset callbacks. USB power cycling, real interface clocks and native OBS audio reception still require hardware checks. The [physical hardware record](multichannel-acceptance.md#windows-asio-hardware-and-routing) covers the community results on earlier binaries.

## Camera and encoding

For [#35](https://github.com/steveseguin/game-capture/issues/35), the original Media Foundation list contained one C920. The candidate listed the C920 once plus OBS Virtual Camera. Selecting the virtual camera by its exact DirectShow ID delivered 1280×720 to Chrome at about 30 fps without receiver drops or packet loss. This used the installed virtual camera's standby feed. Median capture-to-submit delay fell from 57 ms to 16 ms after retiring stale queued camera frames. The local command is `node native-qt/e2e/windows-nvidia-loopback.js <exe> <reports> 1 6 --camera-id=<id> --fps=30 --resolution=1280x720 --cases=nvenc.h264`.

For [#20](https://github.com/steveseguin/game-capture/issues/20), Auto and NVIDIA both selected FFmpeg h264_nvenc without activating the NVIDIA H.264 Media Foundation transform. No crash occurred in ten initial and six follow-up launches with a 1080p60 Spout source. Several runs failed cadence checks. Four further alternating Auto/NVIDIA launches with GPU acceleration disabled in the receiver delivered 59.94–60.04 decoded fps and 59.36–59.60 fresh submissions per second with no receiver drops. The reporter's RTX 2080 Ti and OBS lock state after a crash remain unverified.

## Loss and capture timing

The following [#29](https://github.com/steveseguin/game-capture/issues/29) runs used the 1080p60 detail pattern at 12 Mbps. The burst runs dropped 12 packets every two seconds for ten seconds with a 400 ms viewer target. The FEC probes used eight seconds of loss and the harness's 200 ms target. The relay permits retries. The parity probe dropped two parity packets then switched to media drops when the publisher paused FEC. The CPU viewer option disables GPU acceleration in the receiving Chrome process.

| Run | Packets returned | Viewer freezes | Decoded fps | Fresh submissions/s |
|---|---|---|---|---|
| H.264 burst, default viewer | 60/60 | 4 | 51.11 | 41.58 |
| H.265 burst, default viewer | 60/60 | 0 | 58.99 | 59.50 |
| H.264 burst, CPU viewer | 60/60 | 0 | 60.05 | 57.56 |
| H.264 FEC media drops, default viewer | 20/20 | 0 | 59.94 | 59.66 |
| H.264 FEC parity drops, default viewer | 20/20 | 1 | 54.11 | 59.73 |
| H.264 FEC parity drops, CPU viewer | 20/20 | 2 | 51.65 | 12.20 |
| H.265 burst, default viewer, repeat | 60/60 | 2 | 58.08 | 59.67 |
| H.264 FEC parity drops, CPU viewer, repeat | 20/20 | 1 | 54.27 | 59.72 |

The first H.264 burst run had a 476 ms capture gap. H.265 dropped 13 decoded pictures on the default viewer. The CPU viewer rejected H.265 and setup timed out after fallback, so it produced no HEVC measurement. Its subsequent parity run used the same Spout sender and had low capture cadence after that abrupt stop. The last two runs used a fresh Spout sender and the relinked build. Both captured 60 frames/s with no capture gap over 22 ms. HEVC still froze for 448 ms in total and the parity run froze for 893 ms. The two viewer configurations ran on successive builds with different Spout retry timing. These observations do not isolate GPU contention or establish that the new FEC guard reduces freezes. Leave FEC off by default. Feedback now pauses new parity for five seconds during heavy repair demand while retries continue. Sustained burst loss and playback stalls remain open.

For [#26](https://github.com/steveseguin/game-capture/issues/26), `windows-nvidia-loopback.js` reports callback, capture, submission, packet and send rates over each stage's own timestamps, plus maximum gaps and counts over 50 ms. With `--motion --cpu-viewer`, the source drew 56.55 times/s. Windows Graphics Capture delivered 153 frames at 12.20/s with a maximum gap of 173 ms. The publisher accepted every arrival and read 153 different markers. There were 140 picture changes in 670 submissions. Chrome decoded 59.48 fps with zero packet loss and displayed 12.23 measured changes/s. This reproduces the low input cadence before encoding. See the earlier [active-display comparison](windows-incoming-issues-2026-12-25.md#active-display-follow-up-december-26).

A separate eight-second Windows Graphics Capture probe with Game Capture closed reproduced the issue on the same foreground WebGL window. The default 16 ms minimum update interval yielded 103 distinct readable markers and a 1 ms interval yielded 102. The page drew about 56 times/s in both runs. This suggests a display or presentation dependency. The exact cause remains open. Changing the encoder or forcing a 1 ms interval would not address the measured bottleneck.

# Windows packet loss experiments, December 27, 2026

For a VDO.Ninja viewer on a connection with about 100 ms round-trip time, **start at `&buffer=400` when audio and video are both affected**. Try `&buffer=200` for a shorter delay if losses are brief. The extra playout time adds latency. Neither bitrate cuts nor a larger buffer consistently eliminated freezes when retries were also lost.

Except where indicated, these are short local experiments with the packaged Windows candidate at `d10d085`, SHA-256 `745b3fefb48b1cb02e69f09852e1fecf9441225b7855750f2587129439c8f040`. Windows 11 Pro build 26200, Chrome 143.0.7499.4, TITAN RTX. A local relay added 45 ms each way. The measurements below use synthetic signals and loss. The contributor's 346-second trace and macOS viewer were unavailable. Some independent audio and video trials ran concurrently. No transport defaults changed.

## Audio in the actual viewer

For [#28](https://github.com/steveseguin/game-capture/issues/28), Playwright loaded the public VDO.Ninja page in Chrome. The harness routed signaling locally, removed external ICE servers and forwarded media over local UDP. It left audio negotiation to VDO.Ninja. Each run used two simultaneous receivers, one six-channel multiopus and one stereo Opus, with synthetic 48 kHz input, 384 kbps requested and RED off. Over eight seconds the relay dropped up to three consecutive packets per hundred. Each pair of counts lists six-channel first, then stereo.

| Viewer parameter | Returned / dropped | Audio NACKs | Additional concealed samples |
| --- | --- | --- | --- |
| Omitted | 0/24, 0/24 | 0, 0 | 10,880, 11,520 |
| `&buffer=200` | 27/27, 24/24 | 9, 8 | 0, 0 |
| `&buffer=400` | 24/24, 24/24 | 8, 8 | 0, 0 |

The buffered runs passed the decoded channel checks. A repeat at 400 ms recovered 25/25 and 24/24 with zero additional concealment. The unbuffered run failed the recovery check. Concealment counts exclude startup and include one second of settling. Chrome's answer omitted the audio NACK line even when retransmissions worked. A separate control removed audio NACK from the offer delivered to the viewer. With a 400 ms target and single-packet drops both receivers then lost 8/8, versus 8/8 repaired with the original offer. This supports keeping the publisher offer and verifying actual feedback before changing the viewer.

The separate local receiver fixture explicitly adds feedback in its answer. The native multiopus run passed with 8/8 repairs for each viewer. With the rewritten mapping, one run requested 400 ms but measured just 10 ms of buffering and no repairs on either viewer. A repeat measured 344 and 354 ms and repaired 8/8 on both. Check the measured buffer and concealment alongside the requested value.

## Combined loss in the VDO.Ninja viewer

A separate one-off comparison used the same local signaling and two VDO.Ninja receivers. The publisher sent an animated high-detail window, FFmpeg NVENC HEVC at 1080p60 and synthetic six-channel Opus at 510 kbps. Windows process audio capture used the source window. Spout was only used in the video-only trials. In each 30-second observation the relay independently discarded about 10% of audio and video packets, including retries, during seconds 3–4 and 13–15. It used a repeatable sequence per SSRC. The receiver counters include the remaining time for recovery.

Values are six-channel viewer / stereo viewer. The measured audio buffer is mean jitter-buffer time since connection. Concealment, packet loss and freezes are changes over the observation window.

| Video rate | Requested buffer | Measured audio buffer | Audio packets lost | Concealed samples | Video freezes | Seconds frozen |
| --- | ---: | --- | --- | --- | --- | --- |
| 12 Mbps | 400 ms | 367 / 378 ms | 0 / 0 | 0 / 0 | 2 / 1 | 0.55 / 0.33 |
| 6 Mbps | 400 ms | 235 / 238 ms | 8 / 8 | 4,526 / 4,351 | 1 / 1 | 0.39 / 0.39 |
| 12 Mbps | 700 ms | 652 / 657 ms | 0 / 0 | 0 / 0 | 1 / 1 | 0.61 / 0.63 |
| 12 Mbps | 200 ms | 185 / 190 ms | 3 / 2 | 320 / 958 | 1 / 1 | 0.23 / 0.28 |

At 6 Mbps the viewer targets at the end were 182 and 210 ms despite the 400 ms URL setting. Buffering differed as well as bitrate, so this does not show that reducing bitrate caused audio loss. The 200 ms run logged one video send failure during setup, before measurement. All four runs passed the post-loss channel checks, but each viewer reported at least one video freeze. Each setting ran once. The best starting point for this workload is 400 ms at a bitrate the connection can sustain, followed by a rehearsal on the real path.

## Video bursts and repeated loss

For [#29](https://github.com/steveseguin/game-capture/issues/29), a 1080p Spout detail sender fed FFmpeg NVENC and a local Chrome peer. Each 12-second trial scheduled six losses, starting after 800 ms and spaced two seconds apart. Scheduling by elapsed time keeps the number of bursts fixed across bitrates. Each trial allowed 1.2 seconds for late repairs. The new burst check requires recovery, no observed freezes and the existing frame-rate and encoder checks.

**Consecutive packets.** With 12 consecutive packets dropped per burst and retries allowed immediately, H.264 and HEVC each returned 72/72 at both 200 and 600 ms. Chrome reported zero freezes and 59.01–60.03 decoded fps. Total across four trials was 288/288. These results only cover short bursts.

**Repeated loss of a single packet.** The relay dropped a single packet in each burst and discarded retries for the first 380 ms. Every setting below failed at least one requirement. Values are H.264 / HEVC. The starting configuration used 12 Mbps and 60 fps.

| Viewer target | Change | Packets returned out of six | Freezes | Decoded fps |
| ---: | --- | ---: | ---: | ---: |
| 400 ms | None | 2 / 2 | 4 / 4 | 56.08 / 56.36 |
| 600 ms | None | 2 / 2 | 0 / 0 | 58.48 / 59.45 |
| 600 ms | Repeat | 2 / 2 | 0 / 0 | 57.64 / 57.65 |
| 800 ms | None | 5 / 6 | 3 / 3 | 55.44 / 55.26 |
| 800 ms | Repeat | 6 / 6 | 3 / 3 | 54.97 / 54.52 |
| 800 ms | 6 Mbps | 5 / 4 | 3 / 3 | 55.46 / 55.21 |
| 800 ms | Video pacing | 6 / 5 | 3 / 3 | 54.71 / 55.67 |
| 800 ms | 30 fps | 5 / 6 | 4 / 4 | 26.80 / 26.35 |
| 1,400 ms | None | 2 / 2 | 6 / 4 | 52.89 / 56.16 |

At 600 ms both receivers reported unrecovered packets without reporting a freeze. At 800 ms every packet returned in the repeat run, yet Chrome reported 1.19 and 1.26 seconds frozen. One unrecovered H.264 packet in the first 800 ms run had retries at 99, 230 and 334 ms and none after the withholding window. The relay observes packets, not the sender's internal decisions. The results do not establish whether Chrome stopped requesting each missing packet or a request went unanswered. Extending the sender history alone would not address the freezes with full recovery.

## Direct H.264 video FEC

These measurements predate the five-second pause after a viewer requests a missing parity packet. See the [0.2.71 release measurements](release-0.2.71-windows-validation.md) for the updated behavior. The current parity comparison continues dropping ordinary H.264 packets during the pause to keep the total loss count comparable.

Video FEC is opt-in. The direct H.264 viewer must accept both RED and ULPFEC. The HEVC runs above rely on retransmissions. Audio RED is independent. The publisher checks feedback about once a second. It needs a video report less than three seconds old, loss or repair demand of at least 0.25% and below 4%, and no round-trip time increase over 40 ms. A short burst can finish before protection starts. The sender also skips frames under ten packets and groups that would cost too much bandwidth.

Previously the sender split each frame into groups of 16 packets and left a final group of one to nine unprotected. For a 23-packet frame, losing even one of the last seven packets required a retransmission. The fix includes those fragments in the previous group with the [long mask in RFC 5109](https://www.rfc-editor.org/rfc/rfc5109.html#section-7). This adds four header bytes to the affected parity packet. Each parity packet can restore one missing member of its group.

The comparison used the baseline above and a packaged Windows build with the mask change (SHA-256 `15a5ea85f04ba80d6eee65ac715b287f24681eea4b9446c84de8220e1ead6275`). Both used the local Chrome receiver, 45 ms each way, a 200 ms viewer target, FFmpeg NVENC H.264 at 1080p60 and 12 Mbps, and the detailed Spout pattern. After an eight-packet burst to trigger FEC, the relay dropped the last media packet of selected RED frames with the previously uncovered tail. It blocked every retry of those packets and matched their RTP timestamps to Chrome video frame callbacks. Chrome still counted the missing original packets as loss. A callback confirms presentation, though the browser can skip callbacks.

| 12-second trial | Target frames observed / targeted | Decoded fps | Freezes | Seconds frozen |
| --- | ---: | ---: | ---: | ---: |
| Original | 0/52 | 27.62 | 6 | 6.87 |
| Longer mask | 88/104 | 60.00 | 0 | 0 |
| Longer mask, repeat | 15/17 | 59.98 | 0 | 0 |
| Longer mask, final harness | 15/17 | 60.05 | 0 | 0 |

The number of targets varied with frame sizes and how long FEC stayed active. The check requires at least ten targets, callbacks for at least 75% of them, successful recovery of the initial burst, the expected RTP loss and the usual cadence checks.

**Media versus parity loss.** Two seven-second comparisons used the same eight-packet trigger followed by twelve individual losses at least 100 packets apart. Both allowed all retries. The relay identified parity by its position after the media marker at the same RTP timestamp on this ordered local path. All 20 packets returned in each run.

| Dropped after trigger | Decoded fps | Freezes | Seconds frozen |
| --- | ---: | ---: | ---: |
| RED media packets | 60.07 | 0 | 0 |
| RED parity packets | 53.43 | 2 | 0.94 |

The parity run failed the freeze check. Media and parity share one RTP sequence space. The result shows that even a gap in recovery traffic can coincide with playback stalls. It does not identify which receiver step stalled. The mask change cannot restore a missing parity packet. In separate ordinary burst checks with video FEC off, the patched build returned 72/72 for each of H.264 and HEVC at 200 ms, with zero freezes.

**Mixed loss.** In separate nine-second probes with an 800 ms viewer target, the relay dropped every hundredth packet on the video stream, including recovery traffic. With FEC off, 138/138 packets returned and Chrome froze for 1.11 s. With the old FEC, 144/144 returned and Chrome froze for 6.80 s. With the longer mask, 145/145 returned and Chrome froze for 4.18 s. These short runs used different packet counts and do not establish a general advantage for FEC. A returned packet can arrive too late for playback.

## Hardware status

Windows enumerated Focusrite USB and Thunderbolt ASIO drivers but neither initialized in the packaged app. The selected input stayed off. No Scarlett 16i16 or Fireface UCX endpoint was connected. No physical six-input, reconnect or live buffer-change result is claimed for this build. See the [versioned ASIO evidence](multichannel-acceptance.md#windows-asio-hardware-and-routing) for the earlier community pass.

## Repeat the controlled runs

Use a fresh output directory and a packaged Windows executable. The six-channel harness needs its desktop QA dependencies, an audio playback endpoint and internet access for viewer assets. It plays reference tones. Keep monitor volume low. The site comparison requires synthetic capture, never joins a public room and does not change the deployed viewer. Set `--viewer-buffer-ms=0` to omit the viewer buffer parameter. This is a negative control and can return a failing exit code.

```powershell
node native-qt/e2e/six-channel-packaged-e2e.js --publisher=$exe --output=$reports/audio200 --audio-nack=true --synthetic-capture=true --vdo-viewer=true --audio-loss-burst=3 --viewer-buffer-ms=200
```

For video, run the packaged app and `spout_test_sender` on the same GPU. Start the fixture at 1920×1080, 60 fps with `--name=LossQA --pattern=detail`. Allow at least a minute per two-codec comparison. To repeat the options above change `--viewer-buffer-ms`, add `--video-pacing`, or set `--fps=30` or `--bitrate-kbps=6000`. The separate `--retry-loss` and `--delayed-nack` checks still require proof of a repair beyond the old 512-packet history.

```powershell
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 12 --spout-sender=LossQA --cases=ffmpeg_nvenc.h264,ffmpeg_nvenc.h265 --burst-loss=12 --viewer-buffer-ms=200
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 12 --spout-sender=LossQA --cases=ffmpeg_nvenc.h264,ffmpeg_nvenc.h265 --burst-loss=1 --withhold-ms=380 --viewer-buffer-ms=800
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 12 --spout-sender=LossQA --ffmpeg-h264 --fec-loss=tail
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 7 --spout-sender=LossQA --ffmpeg-h264 --fec-loss=media
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 7 --spout-sender=LossQA --ffmpeg-h264 --fec-loss=parity
```

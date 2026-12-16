# Windows input and encoder checks, 16 December 2026

The publisher was the locally deployed x64 Release package of Game Capture 0.2.69 with Qt and the bundled FFmpeg. Its SHA-256 was `41c7fce9edc8ac9abe557caf5e5768ea06a2e956398a6ff0239854430c569fe4`. This was an unsigned candidate. No installed release was replaced.

## ASIO input and received audio (#22)

An independent process generated eight signals in JACK2 1.9.22. JackRouter delivered them as ASIO inputs to the stock publisher. A separate run used actual Windows playback on Realtek Digital Output and FlexASIO 1.10b capturing the WASAPI loopback of that endpoint. The virtual drivers were registered temporarily for one user. ASIO4ALL opened two unconnected Realtek Line In channels. An independent host confirmed the channel names and received 255 entirely zero blocks, so those channels provided no signal evidence.

Chrome 143 received two simultaneous local WebRTC streams. The receiver saved decoded PCM before speaker remapping for six-channel multiopus and stereo Opus. Video captured the reference window. All rows below had clean exits, zero reported queue overflows, zero source underruns, zero lost packets and zero concealed samples during measurement. The ASIO callback total includes startup and shutdown.

| Input | Rate / block | Seconds | Input map | Callbacks | Max channel skew | Median video minus audio, six / stereo |
|---|---|---:|---|---:|---:|---:|
| JackRouter | 48 kHz / 512 | 75 | 1,2,3,4,5,6 | 8,035 | 0.312 ms | 49.0 / 48.8 ms |
| JackRouter | 44.1 kHz / 441 | 32 | 8,7,0,0,7,8 | 3,930 | 0.208 ms | 34.4 / 24.2 ms |
| JackRouter | 96 kHz / 1024 | 35 | 7,8,5,4,2,1 | 3,992 | 0.375 ms | 44.1 / 44.3 ms |
| JackRouter | 48 kHz / 128 | 35 | 1,2,3,4,5,6 | 16,020 | 0.104 ms | 45.6 / 45.3 ms |
| JackRouter | 48 kHz / 256 | 180 | 8,7,3,4,1,2 | 35,778 | 0.146 ms | 34.7 / 44.9 ms |
| FlexASIO | 48 kHz / 480 | 35 | 2,1,0,0,1,2 | 4,105 | 0.042 ms | 19.3 / 5.3 ms |
| JackRouter integer | 48 kHz / 256 | 28 | 1,2,8,4,7,5 | 6,356 | 0.125 ms | 42.6 / 27.5 ms |
| JackRouter integer | 48 kHz / 256 | 25 | 7,8,3,4,5,6 | 5,765 | 0.146 ms | 42.6 / 37.2 ms |

The source frequencies were 300, 500, 700, 90, 1100, 1300, 1700 and 1900 Hz. Every two seconds a smooth 200 ms level dip coincided with a white flash. The three-minute run had 90 matched markers and 18,000 packets per receiver. First and last quarter median video offsets were 34.2 and 34.6 ms for six channels, 44.0 and 44.9 ms for stereo. Individual offsets ranged from −28.0 to +81.6 ms and −17.8 to +91.7 ms respectively. These are browser delivery times, including window capture and rendering jitter. A/V offsets across the full table ranged from −30.4 to +122.2 ms. The run cannot establish multi-hour drift or physical display and speaker latency.

- Each slot's spectrum was compared with its reference and each stereo channel with the expected mix. Muted slots had to stay below 0.0005 peak. Channel skew measures the spread of the direct tone envelopes at the falling edge, using a 5 ms moving average.
- The analyzer rejects clipping, 10 ms windows below 10% of the channel's median RMS, and a peak above 10% of that RMS after a 6 kHz high-pass filter. These thresholds are specific to the reference tones. A damaged copy triggered all expected errors for an injected impulse, dropout, mute leak and swapped channels.
- Excerpts of all six decoded channels and both stereo channels were reviewed by ear. The planned dips were audible. No clicks stood out in the excerpts. The full-length signal checks found no click candidates in the table.
- The initial three-minute 128-frame run saved both tracks but the test runner exceeded a DevTools message size limit at shutdown. Both files passed offline analysis. The table uses a fresh three-minute run after bounding transfer sizes. An earlier exploratory 512-frame run showed receiver concealment and was repeated.
- In the packaged routing dialog, the live meters read 38, 38, 0, 0, 38, 38. Switching the first slot to None silenced its meter, restoring it brought the meter back, stopping preview cleared the meters, and restarting restored the map.
- After the temporary driver was removed, a packaged launch using its saved ID published to a private signaling server and exited normally. It warned that the input was unavailable and left the microphone off without opening a substitute.
- A separate stereo publish over localhost UDP was recorded and decoded with FFmpeg. The 12-second recording carried the Realtek loopback's 300 Hz left and 500 Hz right tones. The receiver's two dominant amplitudes were 0.07995 and 0.08002.
- The Windows sample clock had truncated the fractional part of each 100 ns duration. At 512 frames per callback, that loses 11.25 ms per half hour. The fix carries that remainder across callbacks and resets it on a new anchor. A separate arithmetic gate compares accumulated time to total frames for two simulated hours.

A physical six-input interface, external converters and a wired analog loop are still unverified. The product takes ASIO input and publishes to receivers. These runs do not exercise an ASIO playback device as a Game Capture destination.

### Reproduce locally

Use a deployed publisher with Chrome, the project's Node dependencies, Python, NumPy, SciPy and Tk. Use an empty report folder for each run. The report contains private local recordings and diagnostics. Only use dedicated reference signals. Keep the report folder out of Git.

1. Run `game-capture.exe --list-sources=audio-inputs` and copy the chosen ASIO ID. Enumeration includes current-user and machine installations and deduplicates identical class IDs.
2. For the eight-input run, start [JACK2](https://jackaudio.org/downloads/) with a working playback clock, configure JackRouter with eight inputs and automatic connections disabled, and install the Python `JACK-Client` package. The source connects only to Game Capture's eight JACK input ports.
3. From the repository root, run the following command with your paths and device ID.

```powershell
node native-qt/e2e/six-channel-packaged-e2e.js --publisher="<exe>" --output="<new-folder>" --mapped-device="asio:{<id>}" --native-multiopus=true --asio-source=jack --input-map=8,7,3,4,1,2 --capture-seconds=180
```

For stereo playback, install Python `sounddevice`, identify the output with `python -m sounddevice`, and use `--asio-source=output --output-device=<index> --input-map=2,1,0,0,1,2`. Route that output back into the ASIO driver, for example with a [FlexASIO loopback](https://github.com/dechamps/FlexASIO/blob/master/CONFIGURATION.md). Start at a low monitoring volume. Inspect `quality.json`, `results.json` and the individual WAV files. For the GUI journey, run `native-qt/e2e/windows-input-routing.py` with `--publisher`, `--reports`, the exact `--device` name and `--expect-signal` while feeding both inputs.

## NVIDIA encoder (#20 and #21)

The candidate and 0.2.68 (SHA-256 `a780dac9b30936d646d17f7acae903945c6f5d5f1e3ae6f7b1e727c778d7bb34`) ran on a TITAN RTX with driver 610.47. The Intel adapter drives this machine's display. With default graphics preferences, activation of the NVIDIA H.264 MFT returned `0x8000FFFF` in both packages and in a separate minimal Windows Media Foundation program. Even a query by NVIDIA adapter LUID failed. Selecting High Performance for only the executable under review made the NVIDIA adapter first and allowed activation. The temporary preferences were removed.

`native-qt/e2e/windows-nvidia-loopback.js` captured a moving window, published H.264 1920×1080 at 60 fps and 12 Mbps, and decoded in a local Chrome receiver. Runs alternated Auto and NVIDIA NVENC. Each row required an active asynchronous NVIDIA H.264 Encoder MFT. The trace pairs each submission's output timestamp with a packet, excluding the last three submissions during teardown. The submission total includes those three. Receiver fps is measured separately. Packet loss was zero throughout.

| Build and format | Sessions × observation | Submissions | Unmatched before teardown | Decoded fps | Completed drains |
|---|---:|---:|---:|---:|---:|
| 0.2.68 ARGB32 | 4 × 9 s | 2,944 | 11 | 58.89–59.51 | 0 |
| Candidate ARGB32 | 8 × 9 s | 6,067 | 0 | 59.23–59.50 | 16 |
| Candidate ARGB32 | 2 × 60 s | 7,582 | 0 | 59.42–59.49 | 4 |
| Candidate ARGB32 with concurrent audio work | 10 × 4 s | 4,613 | 8 | 58.32–59.89 | 20 |
| Candidate ARGB32 in isolation | 10 × 4 s | 4,596 | 4 | 59.04–59.97 | 20 |
| Candidate NV12 | 2 × 60 s | 7,592 | 0 | 59.43–59.46 | 4 |
| Candidate NV12 in isolation | 10 × 4 s | 4,609 | 0 | 59.13–59.56 | 20 |

For a local comparison, run `node native-qt/e2e/windows-nvidia-loopback.js "<exe>" "<reports>" 10 4`, then repeat with `$env:GAME_CAPTURE_MF_INPUT = "nv12"` in a separate PowerShell session. All 12 NV12 runs were clean on this host. This is a useful alternative to try for #21. Different GPU loads and driver behavior may change the outcome. The default packing stays unchanged.

**Frame loss.** All 11 misses on 0.2.68 followed a packet by less than 1 ms. The old async submission path waited once without servicing output that became available during the wait. It could also return an earlier packet while failing to submit the current input. The candidate continues pumping output and retrying input within the live deadline. None of the candidate ARGB32 misses had the old timing pattern.

**Remaining stalls.** The two short ARGB32 batches failed the stricter check for zero unmatched submissions. Three sessions recorded 3, 5 and 4 consecutive refused inputs. The gaps between encoder packets were about 70, 97 and 81 ms. Each exceeded the 4 ms live backpressure budget at 60 fps. The trace establishes that capture submissions continued while the transform stopped providing packets. The reason for the longer transform stalls remains unresolved. A longer wait would risk blocking live video across several frame intervals.

**Go Live crash.** Warm-up disposal previously depended on pending timestamps, although successful delivery of the last packet cannot establish that the asynchronous encoder has finished. The candidate drains through the completion event before disposal, including when the timestamp queue is empty. Each candidate session logged completion at both warm-up and shutdown. No startup crash occurred on either build here. The suspected driver callback race and its resolution on the reported RTX 2080 Ti are unconfirmed. The RTX 4070 laptop was also unavailable.

## Other reports

- **#16** The printed checklist omitted custom resolution entry. Chrome printed eight pages, fit 375, 768 and 1440 pixel viewports and followed the checklist link to the transparency guide over HTTP.
- **#17 and #18** Audio-only Chunkcast accepted a video freshness option silently. Four packaged runs covered both audio-only and video with the flag on and off. Only the ineffective combination warned. The local receiver decoded 6.63–6.80 seconds of audio per case and video in both video cases.
- **#19** Repeated pulse IDs could disappear from the matched set and leave enough other marks for a pass. Three 36-second media fixtures were encoded and decoded through FFmpeg. The clean pair passed with 16 matches. A repeated ID on either side failed despite 14 unambiguous matches. This covered the analyzer on Windows. A live macOS publisher was unavailable.

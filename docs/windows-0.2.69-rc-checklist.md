# Game Capture 0.2.69 Windows release candidate

Please keep your usual version available. Use a rehearsal stream with test material and start at low monitor volume. Try the section that matches your setup. Use the [signed Windows RC 1](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69-rc.1) for this checklist. It is separate from stable Windows 0.2.68. See the [RC validation report](windows-0.2.69-rc-validation.md) for tests already completed.

## NVIDIA H.264

1. Capture a moving game or window at 1920 × 1080, 60 fps, H.264 and 12,000 kbps. Use **Auto**, then **NVIDIA NVENC**. Check the active encoder each time. Record whether it actually says **NVIDIA H.264 Encoder MFT**. If it falls back to **FFmpeg NVENC**, record the actual encoder and any activation error; do not count it as an MFT run.
2. For [#20](https://github.com/steveseguin/game-capture/issues/20), try ten Go Live and Stop cycles per mode. If the app crashes, stop and report the attempt number, when it crashed and the last few encoder messages.
3. For [#21](https://github.com/steveseguin/game-capture/issues/21), watch a receiver for at least five minutes per mode. Record received fps, packet loss, any visible stalls and any **Async input backpressure** messages.
4. If there are stalls, repeat with **FFmpeg NVENC**. An optional comparison is to run the app from the extracted win64 ZIP in a new PowerShell session with the following setting. Close that session to discard the setting.

```powershell
$env:GAME_CAPTURE_MF_INPUT = 'nv12'
.\game-capture.exe
```

Please include GPU, driver version, Windows build and which display was captured. Successful runs help too.

## ASIO on a physical interface

The signed-build C920 microphone and Scarlett Solo digital loopback results do not validate native Focusrite ASIO or six independent analog inputs.

1. Select the ASIO device and six-channel Opus. Open **Route inputs and check levels** and start preview. Check that the displayed driver input names match the interface.
2. Set the map to 1,2,3,4,5,6. Send a signal to each hardware input in turn. Check the corresponding meter and listen separately to each channel at a six-channel receiver. Note bleed, clicks or missing audio.
3. Check the driver input labels before remapping. At 48 kHz the [Scarlett 16i16 4th Gen](https://userguides.focusrite.com/hc/en-gb/articles/21617018850194-Scarlett-16i16-4th-Gen-Specifications) has analog inputs 1–6; slots 7–8 are loopback. Try `6,5,None,None,5,6` on Scarlett, or `8,7,None,None,7,8` on the [Fireface UCX](https://rme-audio.de/fireface-ucx.html) if the driver lists 7 and 8 as analog inputs. Check both silent slots and the repeated signals, then restart the app to check the saved map. The automated 300/500 Hz test checks this repeat/mute pattern, not six independent physical inputs.
4. Rejoin a stereo viewer while monitoring the six-channel receiver. Compare a clap with its picture near the start and end. Note any sync change. If you test changing the driver's buffer size, do it only in a separate rehearsal. Record whether the route resumes and whether the receiver had to fill an audio gap. The laboratory reset test recovered the route, but hit 90 ms of concealment across two resets. Set the buffer before going live.
5. If the venue uses native OBS 5.1, send a voice-range test signal through slot 4 and verify it at the actual receiver, recording format and stereo downmix. OBS treats slot 4 as LFE; [prior tests](multichannel-acceptance.md) found that OBS stereo downmix omitted it and AAC recording lost the slot-4 tone. Test Chrome stereo fallback separately rather than using it as proof about OBS.

Please reply on [#22](https://github.com/steveseguin/game-capture/issues/22) with the interface, driver, rate, buffer size, channel map, receiver and session duration. A Scarlett 16i16 or RME Fireface UCX result would be particularly useful.

Keep stream links, passwords, tokens, full logs, crash dumps and private recordings out of public comments.

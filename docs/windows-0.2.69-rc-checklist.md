# Game Capture 0.2.69 Windows release candidate

Use the [signed Windows RC 1](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69-rc.1) for a rehearsal with test material. Keep your usual version available and start at low monitor volume. Pick the section that matches your hardware. The [validation report](windows-0.2.69-rc-validation.md) lists the setups already checked.

## NVIDIA H.264

1. Capture a moving game or window at 1920 × 1080, 60 fps, H.264 and 12,000 kbps. Use **Auto**, then **NVIDIA NVENC**. Record the active encoder each time. Only count a successful start as an MFT run if it says **NVIDIA H.264 Encoder MFT**. Report any **FFmpeg NVENC** fallback separately with the activation error.
2. For [#20](https://github.com/steveseguin/game-capture/issues/20), try ten Go Live and Stop cycles per mode. If the app crashes, stop and report the attempt number, when it crashed and the last few encoder messages, even if the encoder name never appeared.
3. For [#21](https://github.com/steveseguin/game-capture/issues/21), watch a receiver for at least five minutes per mode. Record received fps, packet loss, any visible stalls and any **Async input backpressure** messages.
4. If there are stalls, repeat with **FFmpeg NVENC**. An optional comparison is to run the app from the extracted win64 ZIP in a new PowerShell session with the following setting. Close that session to discard the setting.

```powershell
$env:GAME_CAPTURE_MF_INPUT = 'nv12'
.\game-capture.exe
```

Please include GPU, driver version, Windows build and which display was captured. Successful runs help too.

## ASIO on a physical interface

> **December 23, 2026 update.** The [final 0.2.69 hardware report](https://github.com/steveseguin/game-capture/issues/22#issuecomment-7987037842) verified six physical ASIO inputs at 48 kHz on Scarlett 16i16 and Fireface UCX with Chromium. See the [current acceptance record](multichannel-acceptance.md#windows-asio-hardware-and-routing) for later builds and remaining checks. The original RC 1 checklist follows.

RC 1 opened two native Focusrite ASIO inputs on a Scarlett Solo 3rd Gen. Both inputs were unplugged. The 300 Hz and 500 Hz loopback check covered repeated and muted slots. We still need a signal on each of six independent physical inputs.

1. Select the ASIO device and six-channel Opus. Open **Route inputs and check levels** and start preview. Check that the displayed driver input names match the interface.
2. At 48 kHz, map the six physical inputs to `1,2,3,4,5,6`. Send a signal to one input at a time. Check its meter and listen to each channel separately at the receiver. Note bleed, clicks or missing audio.
3. Try the map for your interface below. Check that slots 3 and 4 are silent and the repeated inputs appear in the expected pairs. Restart the app and check the saved map.
   - [Scarlett 16i16 4th Gen](https://userguides.focusrite.com/hc/en-gb/articles/21617018850194-Scarlett-16i16-4th-Gen-Specifications) — use `6,5,None,None,5,6`. Inputs 7 and 8 are loopback at 48 kHz.
   - [RME Fireface UCX](https://rme-audio.de/fireface-ucx.html) — use `8,7,None,None,7,8` if the driver labels 7 and 8 as analog inputs.
4. Rejoin a stereo viewer while monitoring the six-channel receiver. Compare a clap with its picture near the start and end. Note any sync change. Set the buffer size before going live. If you change it in a separate rehearsal, report whether the route resumes and whether you hear a gap. In the FlexASIO check, both resets recovered and the receivers filled in 90 ms of missing audio in total.
5. For OBS 5.1, restore the six distinct inputs and send a voice-range tone through slot 4. Check that slot at the receiver, in the recording and in the stereo downmix. OBS treats slot 4 as LFE. [Earlier checks](multichannel-acceptance.md) lost this tone in the OBS stereo downmix and AAC recording. Check Chrome stereo fallback separately.

Please reply on [#22](https://github.com/steveseguin/game-capture/issues/22) with the interface, driver, rate, buffer size, channel map, receiver and session duration. A Scarlett 16i16 or RME Fireface UCX result would be particularly useful.

Keep stream links, passwords, tokens, full logs, crash dumps and private recordings out of public comments.

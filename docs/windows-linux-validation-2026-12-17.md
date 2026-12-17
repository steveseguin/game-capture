# Windows and Linux validation on main

17 December 2026

The Linux desktop and ARM64 histories landed in [f738413](https://github.com/steveseguin/game-capture/commit/f738413). [354d00a](https://github.com/steveseguin/game-capture/commit/354d00a) added the failure diagnostics from [PR #10](https://github.com/steveseguin/game-capture/pull/10). The PR targeted the retired Linux branch, so GitHub shows it as closed. Its full commit is in `main`.

The local packages used [3e3b9f1](https://github.com/steveseguin/game-capture/commit/3e3b9f1). Application code stayed unchanged through `d940423`. These were local validation builds. The public release and tags are unchanged.

## Windows 11 x64

- In the extracted release-mode ZIP, the [routing workflow](../native-qt/e2e/windows-input-routing.py) selected a Logitech C920 microphone in the GUI. The GUI routed the two 16 kHz inputs to six slots with the map `2,1,0,0,1,2`, where 0 means silence. The meters followed live routing changes, cleared on stop and the slot assignments survived a clean restart.
- Chrome received 1280×720 video and 48 kHz audio from the C920 camera and microphone. Three stereo and three six-channel observations across viewer changes yielded 900 frames and 3,001 audio packets. The receivers recorded no packet loss, dropped video frames, freezes, audio concealment or clipping. Muted channels 3 and 4 stayed silent. Audio and video measurement spans differed by 21–47 ms. Absolute lip sync was outside the scope of this measurement.
- Four local Chunkcast relay runs exercised selected-window video with audio and audio-only output, each with fresh frames enabled and disabled. FFmpeg decoded the output in each case.

## Ubuntu 24.04 x86-64 under WSL

The [packaged GUI workflow](../native-qt/e2e/linux-arm64-bringup.py) used Xvfb, a window manager, private PulseAudio sources and an independent FFmpeg receiver. Across 15 phases it decoded 2,252 video frames and 3,582,976 audio samples per channel from loopback MPEG-TS. Coverage included mute, push-to-talk, reconnect, microphone loss and restoration, restart, cropping, cursor visibility, desktop and monitor capture, and moving the selected app between audio outputs. Three fresh profile saves survived relaunch.

The first package crashed when quitting with restored settings. Valgrind traced invalid writes to Qt 6.4.2 form layout calculations after rows were hidden. The fix refreshes those layout items on Qt 6.4 while retaining their widgets. The rebuilt package restored settings and quit cleanly three times, removed its control discovery file and shut down its child processes. The layout errors disappeared. A separate `waitid` warning also occurred in an isolated Qt program launching `/usr/bin/true` through `QProcess`.

We extracted the DEB with `dpkg-deb --raw-extract` and verified the executable and manifest against the staging directory. The [GTK input workflow](../native-qt/e2e/linux-input-publish.py) decoded 862 frames across motion, a static window, resize, late reception and two restarts. Its GTK source needs `python3-gi-cairo` to draw the reference markers.

A second DEB run exercised [output and source recovery](../native-qt/e2e/linux-arm64-bringup.py) and decoded 1,048 frames in seven phases. It replaced an unexpectedly terminated output helper without losing capture. Stopping a stalled output took 2.93 seconds. Closing the source window stopped video capture, audio recording and publication. A newly opened window with the same title stayed idle until selected. The application then published it and completed another stop, restart and clean exit.

The recovery script previously expected the portable archive's private FFmpeg binary and an older source-loss message. It now verifies the DEB's declared system FFmpeg dependency and checks the owning process before interrupting the helper. It recognizes the desktop guidance shown by the current Linux UI.

## Hosted Ubuntu 24.04

[Run 49983048365](https://github.com/steveseguin/game-capture/actions/runs/49983048365) built native x86-64 and ARM64 packages at `3fd9ce8`. Each runner passed 15 media phases, three restored exits and ten save-and-relaunch cycles. The receivers decoded 2,254 frames on x86-64 and 2,261 on ARM64.

[Run 49984481011](https://github.com/steveseguin/game-capture/actions/runs/49984481011) added recovery on both architectures at `d940423`. Both packages passed. We downloaded the results, checked the source archive hashes, verified the DEB architectures and compared every packaged payload file against its manifest.

| Runner | Desktop phases | Recovery phases | Frames decoded | Stalled output stop | Profile saves and relaunches |
| --- | ---: | ---: | ---: | ---: | ---: |
| x86-64 | 15/15 | 7/7 | 3,312 | 2.92 s | 10/10 |
| ARM64 | 15/15 | 7/7 | 3,301 | 3.20 s | 10/10 |

Both runners reported clean shutdown after restoring settings, removal of the control discovery file and no remaining child processes.

## Separate gates and scope

- The update checker, window capture and main window gates passed on Windows and Linux. The Windows GDI fixture sometimes exceeded the 100 ms preview budget with Qt's offscreen plugin. The gate now allows up to 1.5 seconds for its first frame, then checks opacity and all three color channels. It passed 40 consecutive runs. The application's timeout is unchanged.
- Linux packaging and audio diagnostic gates passed. The source archive excluded an unrelated untracked file.
- This run did not exercise a physical Linux desktop, Wayland, physical ASIO hardware or macOS. The restored [Mac profile workflow](../native-qt/e2e/macos-output-profiles.py) passed a Python syntax check only.

| Artifact | SHA-256 |
| --- | --- |
| Windows ZIP | `cfedeec2c2e9867261939b8bad4672e6971a4bec937795e82208cc195d125957` |
| Windows executable | `08f27afc99fc65304f58a1d6130d157a82ac2e20260aaa519f0f4bf30a3109c8` |
| WSL amd64 DEB | `d37e850e655e57fb00800ece79b872f250ac3574b4267bd4e41d52e45464803f` |
| WSL amd64 executable | `7c7807881902f983ffe6c9c7b109b90389d0e0544e1f6d45c1f2cfd701c9c9f6` |
| Hosted amd64 DEB | `1a0fd6216b621263b49e61e14971596aa0a8e902378b2eeb1839bfb1ec29569c` |
| Hosted arm64 DEB | `7c5ede55cbed2dfec1292412b405eade7dc45442abb00b9b31018cb15f485463` |

# Windows NVENC and ASIO validation, 2026-12-23

I ran the extracted Windows x64 Release package on Windows 11 build 26200 with a TITAN RTX and NVIDIA driver 610.47. The host also has Intel graphics. The NVIDIA runs used the high-performance GPU preference for the temporary executables. All receivers ran locally. The candidate is unsigned and unpublished.

| Artifact | SHA-256 |
| --- | --- |
| Signed 0.2.69 executable | `986a9a81bb414b25df1624034d33156d4e902888282f46c3cbeb5cd0b28be312` |
| Candidate ZIP | `5ad54ee922ab8d905a357d494e1b0a96a68f87c49b2ed97bc4978b141e868470` |
| Extracted candidate executable | `1bee04f70a39948bcaa73e6f37488e501997d72aa3e79299ed18344b53789a14` |
| Packaged FFmpeg | `cfa7457eab838db74cb8888ccaf46549a931a2913312e8dede423a26ddac33d5` |

## NVIDIA H.264 startup

The [RTX 2080 Ti report](https://github.com/steveseguin/game-capture/issues/20#issuecomment-7940457913) describes crashes during encoder replacement after warm-up. On this TITAN RTX the previous path explicitly shut down the transform, then encountered an unimplemented `DetachObject` and called activation shutdown as well. The candidate gives the NVIDIA H.264 activation responsibility for shutdown, checks completion and retains the fresh live encoder boundary.

I used the packaged GUI to capture an animated window and send H.264 over UDP to a local MPEG-TS receiver. Each mode ran ten Go Live and Stop cycles in one process. Settings were 1920×1080, 60 fps, 12,000 kbps and no audio. Each cycle required the NVIDIA H.264 Encoder MFT, growing receiver data, two completed drains, two completed shutdowns and a return to Stopped.

| Selection | Successful cycles | Completed shutdowns | Decoded frames across cycles |
| --- | ---: | ---: | ---: |
| Auto | 10/10 | 20 | 1,614 |
| NVIDIA NVENC | 10/10 | 20 | 1,597 |

These were short cycles with about 2.5 seconds of publishing after selection. The reporter used an OBS projector and longer holds on driver 621.47. The crash did not reproduce on the TITAN RTX even with the signed build. Confirmation on the affected hardware remains open.

## FFmpeg HEVC latency

I compared [the proposed HEVC queue change](https://github.com/steveseguin/game-capture/issues/25) with the signed default and a manual override. A timestamped Spout2 source fed a local WebRTC publisher and Chrome receiver at 1080p60 and 12 Mbps. Each row gives three run medians in milliseconds. Submission time and packet time were paired by output timestamp. The display estimate uses the source timestamp decoded from the picture and Chrome's expected display time. The sessions were video only.

| HEVC configuration | Submission to packet | Source to expected display | First warm-up packet |
| --- | --- | --- | --- |
| Signed 0.2.69 default | 69.48, 69.50, 69.50 | 177, 179, 190 | Frame 4 |
| Signed 0.2.69 with `-delay 0` | 36.12, 36.12, 36.12 | 136, 136, 149 | Frame 2 |
| Candidate default | 36.12, 36.07, 36.10 | 153, 143, 136 | Frame 2 |

Across nine timestamped candidate runs including four H.264 MFT and two FFmpeg H.264 controls, Chrome decoded 59.91–60.09 fps with zero packet loss and zero reported frame drops. Each trace had one or two unmatched submissions at the end and none earlier. The FFmpeg H.264 control medians were 36.20 and 36.12 ms. A/V sync and AV1 were outside this comparison.

### Capture cadence

The updated loopback check counts distinct source timestamps submitted to the encoder. The repository's animated `spout_test_sender` produced 59.99, 60.00 and 59.11 distinct frames/s with Auto, NVIDIA NVENC and HEVC respectively. All three runs passed.

**Window motion failed on this host.** Chrome rendered about 57 fps and received about 60 fps, but only 10.2–10.3 distinct captures/s reached the encoder. A standalone Windows Graphics Capture probe reading an animated window without Game Capture received 53 frames in five seconds at the default interval and 50 with a 1 ms interval. The signed build also showed low capture cadence. A 60 fps window source still needs verification on a desktop that can deliver it. Spout results alone cannot establish [window performance](https://github.com/steveseguin/game-capture/issues/21).

For a repeat run, start `spout_test_sender.exe --name=GCQA --width=1920 --height=1080 --fps=60 --duration-ms=90000` on the same GPU as the publisher. From the repository root in another terminal, run the following commands with the extracted executable and a report directory.

```powershell
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 2 4 --spout-sender=GCQA
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 4 --spout-sender=GCQA --hevc
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 2 5 --motion
```

## ASIO timing, routing and recovery

The [physical Scarlett and Fireface results](https://github.com/steveseguin/game-capture/issues/22#issuecomment-7987037842) are community evidence. Local runs used a temporary six-input ASIO driver replaying a recorded 48 kHz reference through the packaged GUI. The driver registration was removed after each run.

- Preview showed driver channel names and meters. Routing inputs 2, 1, None, None, 1, 2 gave the expected active and silent meters and survived restart.
- With 48-frame buffers, the fixture supplied 750 callbacks/s instead of the expected 1,000. Preview and live capture warned after two consecutive two-second windows with greater than 6% error in the same direction. Recovery within 3% cleared the warning. Publishing status stayed visible.
- A complete stall and resume triggered and cleared a separate warning. A driver reset reopened the same input at 64 frames. The application reported zero dropped ASIO blocks. The rate warning alone never triggered a driver reset.
- The local UDP receiver decoded six-channel AAC at 48 kHz. One-second samples before the fault and after reset matched the reference in all six slots at 1900, 1700, 700, 90, 300 and 500 Hz respectively. The induced stall produced silence, followed by signal on all six channels.
- When the selected driver failed to open, video continued and all six decoded channels stayed silent. The input warning cleared on Stop.

The warning identifies a sustained delivery mismatch. It cannot recover samples the driver never delivered. Physical Fireface and Scarlett buffer changes with another client open remain unverified locally.

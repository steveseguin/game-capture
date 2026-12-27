# Game Capture 0.2.71 for Windows

The [Windows release](https://github.com/steveseguin/game-capture/releases/tag/v0.2.71) uses [cd5397d](https://github.com/steveseguin/game-capture/commit/cd5397d73813e30630a9de162968f311602da271). The [0.2.69 downloads](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69) remain current for Apple Silicon Macs and Linux.

## Package identity

[Build and signing](https://github.com/steveseguin/game-capture/actions/runs/52073351248) used a clean Windows Release build. The input archive differed from 0.2.70 only in `game-capture.exe`. The [upload workflow](https://github.com/steveseguin/game-capture/actions/runs/52074878847) used those signed artifacts. The [published checksums](https://github.com/steveseguin/game-capture/releases/download/v0.2.71/SHA256SUMS.txt) include the stable aliases and FFmpeg source information.

Windows verified the timestamped Authenticode signatures from Steve Seguin on the installer, portable executable and application. The ZIP and extracted portable files matched byte for byte, including the manifest. All 86 listed files matched the manifest.

| File | SHA-256 |
| --- | --- |
| `game-capture-0.2.71-setup.exe` | `ddc4e356339fd4286fef096e30a630342c5635cab5d219498630d3b40afd802c` |
| `game-capture-0.2.71-portable.exe` | `f00fa6fab0173a9072aacf65a8e4f071f01c6596d8846326e9b421a9ae00df35` |
| `game-capture-0.2.71-win64.zip` | `f7fb4f9b27c101e4080a42b840402a2a2d2207e10adf3c4d1ca20c5dc992a7c4` |
| `game-capture.exe` | `bef95f78ca50af8bf5b0b261324291950f48d75dea6ddba13f29c2661d05b80e` |
| `release-artifact-manifest.json` | `e73a67ceee1ec03f1c6d2f001917f804262962a7ce216f939b0c92548b3aaace` |

## Public downloads and updates

After publication, fresh downloads of all nine assets matched the reviewed hashes. Windows verified the timestamped signatures on the installer and portable executable under both filenames, and on the app extracted from the public ZIP. That copy streamed H.264 at 60.04 decoded fps in Chrome and recovered 72/72 packets across six bursts without a freeze. The live download page showed all three Windows links at 375 and 1440 pixels wide. Each link was keyboard-focusable.

The public 0.2.70 app offered the update and opened the Releases page in the default browser. The 0.2.71 app identified itself as current with the previous release's cached result, on a live check and after restart.

## Installation and playback

The [installation workflow](https://github.com/steveseguin/game-capture/actions/runs/52074853815/job/161017761129) checked a fresh install and upgrade from the published 0.2.70 setup, including executable identity, launch, diagnostics, shutdown and removal. Two other Windows hosts ran software encoding from the signed ZIP for 30 minutes each. [Single-stream playback](https://github.com/steveseguin/game-capture/actions/runs/52074853815/job/161018044916) passed 100 iterations. [Dual-quality playback](https://github.com/steveseguin/game-capture/actions/runs/52074853815/job/161018044975) passed 307 viewer cycles. Each batch finished on its first attempt.

The signed Windows application passed desktop H.264 and VP9 start, browser playback and stop, including capture without the optional border interface. Other passes covered stream ID collisions, peer refresh, data-channel control, ICE connectivity, signaling and Control Center in Edge and two Firefox installations, dual-quality role changes and OBS transparency. The Spout dialog restored the exact sender after restart, waited for a missing sender and retained a manual override. A two-input Windows device previewed at 48 kHz and restored its six-channel mapping after restart.

The full local readiness command returned a failure. Four items were rechecked separately.

- The developer guide still used the previous version in an example. The QA contract passed after correcting that path.
- The window-capture gate failed during the overlapping local runs and passed on its own. A separate full run passed all 24 native gates.
- An MCP stop request timed out. The isolated H.264 and VP9 playback, refresh, stop, export and quit workflows passed. A follow-up QA script needed the desktop helper directory on its Python path. With that script fixed, playback under request pressure and shutdown checks passed. That script is outside the distributed package.
- The updater missed its responsiveness threshold on restart. The complete isolated updater rerun passed, including recovery from network failures, cache checks and shutdown.

No signed payload changed for these reruns.

## What changed under packet loss

Direct VDO.Ninja streams advertise Opus retransmission support and retain a bounded video packet history. H.264 video FEC is optional and off by default. Each recovery packet can restore one missing packet in its group. The sender now covers trailing fragments that previously fell outside a group. If a viewer requests retransmission of a recovery packet, the sender pauses new parity packets for that viewer for five seconds. Retransmissions continue. After the pause, normal receiver feedback determines whether protection resumes.

### Local comparison before signing

Two local Windows Release packages used the same Qt runtime, Chrome receiver, Spout detail source, FFmpeg NVENC H.264 at 1080p60 and 12 Mbps, and a relay adding 45 ms each way. Both packages contained the [longer protection mask](windows-packet-loss-2026-12-27.md). The first used the sender at `669a818` and the second used 0.2.71. Neither was the final signed ZIP.

Each 30-second observation began with eight consecutive losses to trigger FEC. The relay then dropped 320 more packets, targeting parity when present and plain H.264 while the sender sent unprotected frames. The number of losses stayed constant. Their timing and distribution changed with the sender. All 328 packets returned in every run. The table includes 1.2 seconds for late repairs.

| Viewer target | Pause after parity request | Parity drops | Decoded fps | Freezes | Seconds frozen |
| --- | --- | ---: | ---: | ---: | ---: |
| 200 ms | Off | 309 | 19.16 | 20 | 17.64 |
| 200 ms | On | 8 | 54.47 | 4 | 2.24 |
| 400 ms | Off | 264 | 24.06 | 20 | 17.02 |
| 400 ms | On | 8 | 53.48 | 5 | 3.01 |

All four runs failed the zero-freeze target. The pause reduced repeated stalls in this synthetic workload. It cannot prevent the initial gap. One run per setting does not predict performance on a particular connection. For audio dropouts on a link around 100 ms round-trip time, try `&buffer=400` on the viewer and check the actual delay. See the [audio and video comparisons](windows-packet-loss-2026-12-27.md).

The local candidate also missed the cadence target with feedback delayed 450 ms, despite 12/12 retransmissions. When retries were blocked for 380 ms, four of six packets returned. These conditions remain limitations.

### Checks on the signed package

The first local Spout runs overlapped the Windows release checks. The tail and burst runs missed playback targets and the burst logs showed FFmpeg restarts. The following runs used the same signed application, GPU and synthetic source in isolation. These results do not establish the cause of the earlier stalls.

| 1080p60 trial | Result | Decoded fps | Freezes |
| --- | --- | ---: | ---: |
| H.264, clean path | No loss or dropped frames | 59.90 | Unmeasured |
| H.264, final fragments | Chrome presented 18 of 20 targeted frames with retries blocked | 60.03 | 0 |
| H.264, six bursts of 12 | 72/72 returned | 59.97 | 0 |
| HEVC, six bursts of 12 | 72/72 returned | 59.94 | 0 |
| H.264, 30 seconds targeting parity | 328/328 returned, including eight parity losses | 55.12 | 3 |

The clean path records frame drops without sampling the freeze counter. The final-fragment check correlates RTP timestamps with Chrome video callbacks. The original packets stay missing in the receiver's RTP count even when Chrome reconstructs the picture. The sustained run froze for 1.81 seconds in total and failed the zero-freeze check.

**Color.** Chrome decoded the signed FFmpeg NVENC H.264 and HEVC color-bar streams at 60.02 and 59.85 fps with no packet loss or dropped frames. The maximum error was two levels in the color swatches, one in the HD bars and zero in the grayscale samples for each codec.

**Audio.** The packaged publisher sent synthetic six-channel audio to two Chrome viewers using VDO.Ninja with local signaling and media. At a 400 ms target and 45 ms simulated delay each way, the six-channel receiver recovered 27/27 deliberately dropped packets and the stereo receiver recovered 24/24. Both passed channel checks with zero additional concealed samples during loss. A physical Focusrite interface was unavailable. This run does not qualify ASIO hardware.

## Reproduction

Start the Spout test sender at 1920?1080 and 60 fps with `--name=LossQA --pattern=detail` on the same GPU as the packaged application. Use a fresh reports directory, then run the following from the repository root.

```powershell
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 30 --spout-sender=LossQA --ffmpeg-h264 --fec-loss=parity --fec-drops=320 --viewer-buffer-ms=200
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 12 --spout-sender=LossQA --ffmpeg-h264 --fec-loss=tail
node native-qt/e2e/windows-nvidia-loopback.js $exe $reports 1 12 --spout-sender=LossQA --cases=ffmpeg_nvenc.h264,ffmpeg_nvenc.h265 --burst-loss=12 --viewer-buffer-ms=200
```

The script writes `stats.json` before checking the thresholds. A freeze in the parity comparison returns a failing exit code even if every packet was retransmitted.

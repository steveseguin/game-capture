# Game Capture 0.2.69 for Linux

Released December 17, 2026. [Downloads](https://github.com/steveseguin/game-capture/releases/tag/v0.2.69) · [Installation](linux-install.md) · [Linux checksums](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/SHA256SUMS-linux-0.2.69.txt)

Both architectures use [Linux source db31793](https://github.com/steveseguin/game-capture/commit/db31793c8b16b99312b03259845f0782e9136d22).
The original platform archives and Git tag remain unchanged. Use the Linux
application and dependency source archives on the release page for rebuilds.
Portable packages bundle Qt, FFmpeg and runtime libraries from the Ubuntu
22.04 build environment. The DEBs use Ubuntu 24.04 libraries.

## What ran on x86-64

The host was Ubuntu 24.04 on x86-64 with a GeForce GTX 750 Ti. Workflows used
the release packages, isolated desktops, moving sources and separate receivers.
Virtual audio endpoints supplied known signals to the application. No physical
camera or connected microphone was available for this run.

| Workflow | Observed result |
| --- | --- |
| Desktop installation | apt upgraded 0.2.69~linux.2 to 0.2.69. Desktop launch, moving picture reception, quit, saved settings and relaunch passed. |
| X11 on Xvfb with xfwm4 | All 15 phases passed, including moving window, monitor and whole desktop, crop, cursor, system and microphone mix, mute, hold-to-talk, reconnect, microphone removal and restoration, application isolation and output move. |
| Wayland on isolated GNOME | The real ScreenCast portal returned to idle on cancel. The three window captures delivered 125, 149 and 149 distinct picture identities. A remembered source reopened without a chooser on restart and relaunch. Global shortcuts were unavailable in this session. |
| VDO.Ninja and Chrome | Portable H.264 NVENC delivered moving video and audio through mix, mute, unmute, viewer disconnect/reconnect and stream restart. Software H.264 delivered 720p60 in the separate timing workflow. |
| Software fallback and recovery | With GPU visibility restricted, Auto used libx264. Seven phases passed, including output helper loss, stalled output, a replacement source and restart. |
| Native PipeWire application audio | A selected client stayed isolated from its sibling through silence, resume and three output moves. The app did not silently substitute a new process after exit. Explicit reselection restored audio. |
| Multichannel negotiation | Two simultaneous hosted Chrome receivers decoded 144,480 frames of six-channel Multiopus and 144,000 frames of stereo Opus. The 440 and 880 Hz tones stayed in slots 1 and 2. Slots 3–6 were silent. This exercised stereo input. Six discrete inputs remain unverified. |
| OBS | Ubuntu libobs 30.0.2 with the OBS FFmpeg Media Source decoded loopback MPEG-TS H.264/AAC, 362 composited frames, 360 distinct picture identities and 546,558 audible stereo samples. The OBS graphical interface and Browser Source were outside this run. |
| Local control and MCP | An MCP SDK client found the owned window, validated its stream plan and exercised the private stream tool. It captured 243 frames with zero dropped frames or encode failures. GUI observers queried the local diagnostics API and verified shutdown. |
| Missing camera | Camera selection showed the Linux connection and permission guidance, disabled Go live and left capture off. |

## What ran on ARM64

Native Ubuntu 24.04 ARM64 GitHub runners built and exercised the
[portable archive](https://github.com/steveseguin/game-capture/actions/runs/50075059832)
and [DEB](https://github.com/steveseguin/game-capture/actions/runs/50075063390).
Both passed the 15-phase X11 GUI workflow with separate media decoding.
The DEB also passed all seven recovery phases and ten first-save/relaunch
cycles. The executable and manifest hashes in the reports matched the
published payloads. These runners used software encoding and virtual audio.

Minimal runners need the host EGL and OpenGL libraries. An earlier archive
failed to launch without them. The same archive passed after those libraries
were installed. The release workflow and installation guide include them.

## Public downloads

All four release packages and both source archives were downloaded from
GitHub and matched the Linux checksum file. On x86-64, installing the public
DEB and launching the desktop entry delivered 60 distinct picture identities
in each of two sessions separated by a relaunch. The portable download
published to VDO.Ninja with NVENC. Chrome decoded 111–116 distinct picture
identities per phase and the expected audio in all five phases, including
viewer reconnection and restart.

Both x86-64 package formats passed ten updater cases. The live GitHub lookup
returned only the matching package in each app's cache and displayed
“You’re up to date”. The remaining cases covered cache reuse, incompatible
architectures and formats, untrusted links, a simulated newer version and
a failed refresh with the previous release retained. With a newer version
in the private cache, the DEB's Releases link opened the public GitHub
page in Chrome from both keyboard and mouse activation.

The public x86-64 portable download also passed three GNOME Wayland
window captures with 127, 149 and 149 distinct picture identities.
Cancel, retry, crop, source restoration and relaunch passed.

The native ARM64 [public DEB run](https://github.com/steveseguin/game-capture/actions/runs/50077511400)
and [public portable run](https://github.com/steveseguin/game-capture/actions/runs/50077516619)
downloaded the assets and verified them against the published Linux
checksums and the expected build digests. The DEB was installed with apt
and its installed executable compared with the extracted payload.
Each downloaded app streamed software-encoded 960×540 at 30 fps and
stereo AAC to an independent receiver over loopback MPEG-TS. Mixing,
mute, unmute and restart passed. Both passed the same ten updater cases
and selected the correct public ARM64 package for their format.

### Published SHA-256 digests

These values correspond to the original Linux 0.2.69 uploads. GitHub
also served all 12 original Windows and macOS assets and the three Windows
latest-download links. Their asset IDs, file sizes and digests matched the
pre-publication snapshot.

```text
8e51f4c76c831bdfb6bcc670396a1c2c81cd8244bb24bcb22559de426f5ff595  game-capture-linux-0.2.69-dependencies-source.tar.gz
083a5fb015bf8a18f8e7884d843ce9c95e536051acda9d7d178ac20d584a69d9  game-capture-linux-0.2.69-source.tar.gz
4e94b779d94fa693188cb77d439f34f07d41b24c1c1989dc9e02f45f9502b16d  game-capture-linux-amd64-0.2.69-portable.tar.gz
0038c7d6a36dd6e0233faa0289fa7605884a511d68e4b9403d1914a24d59da5e  game-capture-linux-amd64-0.2.69.deb
0ff1cfc6d161492dd92bba6a997c7db45f1e3a534201abcbfc20ee50d5ea5dc5  game-capture-linux-arm64-0.2.69-portable.tar.gz
758c79c1658a47dcefc4f47fe516ae0249907a05fc287b0a53dae69539ebdb02  game-capture-linux-arm64-0.2.69.deb
```

## Audio investigation

The Linux work at `7528d3c`, `e1ed389` and `806cd42` was already in main.
[PR #10](https://github.com/steveseguin/game-capture/pull/10) added diagnostics.
The earlier output-move correction in `f927222` addressed stale PulseAudio
latency and delayed packets that were discarded as already played. A separate
[PipeWire investigation](../native-qt/qa/linux-parity.json) observed a native
writer stall. An independent output recording lost the selected signal even
after capture quit while another signal continued. The trigger remains unknown.
The three moves in this release run passed.

In the 720p60 software workflow a trace showed a 480-frame block leaving
with 403 frames available. The next samples arrived about 0.22 ms later.
Together with the timeline adjustment this left 268 uncovered frames after
startup. The mixer now allows one additional 10 ms interval for an active,
incomplete selected-app block. Complete blocks can still leave promptly.

After the fix a desktop-reference diagnostic measured zero uncovered frames
after the first two seconds. Added A/V offset ranged from −6 to +44 ms at
desktop playback (median +11 ms) and +7.5 to +44.5 ms in the recording.
These are differences from the source reference. Physical camera, speaker
and display delays were outside the measurement.

A separate 30-second paired recording passed all six intervals at 59.6–60.0
received fps with median added offset +5 ms. The 48 kHz receiver reported
zero gaps, clipped samples, silent windows, invalid samples, channel errors
or isolation errors. A check for abrupt jumps across the middle 28 seconds
found a maximum adjacent sample change of 0.0207 full scale at the receiver
and 0.0204 at the source. This is a signal check for clicks on the tone
fixture. Listening through physical speakers was outside this run.

## Reproducing the workflows

See [ARM64 setup](linux-arm64.md) and [portable builds](linux-portable.md).
The [packaged media workflow](../.github/workflows/linux-packaged-media.yml)
runs the GUI and decodes media separately. Use the extracted bundle and its
manifest hash with the scripts in [native-qt/e2e](../native-qt/e2e). The
Chrome workflow uses `linux-arm64-bringup.py --webrtc --encoder=nvenc`.
For the short timing run use `linux-av-sync.js --seconds=30 --encoder=software`
with an isolated audio service. For the diagnostic add
`--source-reference=desktop --receiver-playback=owned-sink --receiver-desktop-reference=true --trace-audio=true`.
For native application isolation use `linux-audio-publish.js --matrix=apps-gui --case=selected-app --app-playback-backend=pipewire --app-output-moves=3`.
Run timing measurements separately from other CPU-intensive workflows.

## Coverage limits

The DEB targets Ubuntu 24.04. Debian desktops, Raspberry Pi, Jetson, other
GPU drivers, VAAPI, V4L2 M2M and physical hot-plug were outside these runs.
[Earlier ARM camera results](../native-qt/qa/linux-arm-camera.json) apply
to their recorded builds. Linux screen capture supplies opaque pixels.
Some compositors suspend fully covered windows. Keep the source visible or
capture a monitor. These were short functional sessions.

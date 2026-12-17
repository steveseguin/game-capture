# Installing and using Game Capture on Linux

Choose the file for your CPU with `uname -m`. Use **amd64** for
`x86_64` (Intel or AMD) and **arm64** for `aarch64`. Both are 64-bit.

## Download Game Capture 0.2.69

| CPU | Portable archive | Ubuntu 24.04 |
| --- | --- | --- |
| x86-64 | [Download amd64 tar.gz](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-amd64-0.2.69-portable.tar.gz) | [Download amd64 DEB](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-amd64-0.2.69.deb) |
| ARM64 | [Download arm64 tar.gz](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-arm64-0.2.69-portable.tar.gz) | [Download arm64 DEB](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-arm64-0.2.69.deb) |

[Linux SHA-256](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/SHA256SUMS-linux-0.2.69.txt) · [Linux source](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-0.2.69-source.tar.gz) · [Dependency sources](https://github.com/steveseguin/game-capture/releases/download/v0.2.69/game-capture-linux-0.2.69-dependencies-source.tar.gz)

The Linux packages use [commit db31793](https://github.com/steveseguin/game-capture/commit/db31793c8b16b99312b03259845f0782e9136d22).
See [release verification](linux-0269-validation.md) for the environments and devices exercised.

## Choose a package

| Package | Intended environment | Startup |
| --- | --- | --- |
| Portable tar.gz | Desktop Linux with glibc 2.35 and GLIBCXX 3.4.30 or newer | Extract the whole archive and run `./AppRun` inside it |
| DEB | Ubuntu 24.04 with distribution Qt 6 and FFmpeg 6.1 libraries | Install with apt, then open Game Capture in the application menu |

The portable archive includes Qt, FFmpeg and client libraries. It needs the
host graphics stack. On a minimal Ubuntu desktop install `libopengl0 libegl1
libglx0 libdrm2` if missing. Use the portable build on compatible Debian
desktops where apt cannot satisfy the Ubuntu package dependencies. Alpine
and other musl systems are outside the supported runtime.

Download the package and `SHA256SUMS-linux-0.2.69.txt` into one directory.
Verify the entry for the file you downloaded before opening it. For example,
on x86-64 with the portable archive, run

```sh
file=game-capture-linux-amd64-0.2.69-portable.tar.gz
grep -F "  $file" SHA256SUMS-linux-0.2.69.txt | sha256sum --check -
tar -xzf "$file"
./game-capture-linux-amd64-0.2.69-portable/AppRun
```

For the Ubuntu package use the matching DEB filename instead, for example
`sudo apt install ./game-capture-linux-arm64-0.2.69.deb` on ARM64.

For a portable upgrade, quit the app, extract the new archive into a separate
directory, then run the new `AppRun`. Keep the old directory for rollback.
For a DEB upgrade, quit and install the new DEB with `apt install`. To remove it,
use `sudo apt remove game-capture`. Preferences and password-store entries are
retained. Use File → Reset to Defaults to explicitly clear them first.
Updates open the Releases page. Choose the same architecture and package type.
No package upgrades drivers or restarts the desktop/audio service.

## Capture controls

Select **Window / Desktop**, then a window, monitor or **Entire desktop**.
On Wayland, select the window or monitor entry and complete the desktop chooser.
Preview uses the same permission session as Go Live. Stop releases capture.

Advanced settings provide **Show cursor**, four **Crop** margins in source
pixels, and **Remember Wayland source**. Crop is applied before output scaling.
A crop that removes the source is rejected. Camera capture is unaffected.
Remembering is optional, requires desktop support and may still prompt when a
source or permission changes. Turn it off to forget saved restore tokens.

**Enable global shortcuts** registers Ctrl+Shift+F8 for Start/Stop,
Ctrl+Shift+F9 for microphone mute, and Ctrl+Shift+F10 for hold-to-talk.
Releasing hold-to-talk mutes the microphone. X11 reports conflicting grabs.
Wayland asks the desktop to bind the actions and displays the actual granted
shortcuts. Denial or an unavailable portal leaves ordinary GUI controls usable.

Choose **Reconnect selected audio** to reopen the configured audio inputs while
video stays live. Reconnect the device first. Explicit devices stay selected.
When a default device was selected, this action opens the current default.
Changing to a different source still requires Stop and selecting it explicitly.
Selected-app audio monitors are recreated when that playback stream moves to
another output. A stalled app or audio service may still require repair outside
Game Capture. The app reports the stall.

## Audio and OBS

Choose **Selected window/app audio** to isolate an application. On Wayland
choose **Audio app** explicitly. Use **System audio** to include the whole output.
Select a microphone separately to mix it in. Linux captures stereo PCM from
PulseAudio or PipeWire-Pulse. Six-channel output cannot recover discrete inputs
from a stereo source. The Windows ASIO routing panel is platform specific.

For a VDO.Ninja stream, use **Copy Link** and paste the viewer URL into an
OBS Browser Source. Keep the password-bearing URL private. For a local feed,
choose **UDP / MPEG-TS (LAN)**, set `udp://127.0.0.1:47135`, then add an OBS
Media Source with **Local File** disabled, that same input URL and format
`mpegts`. Linux desktop capture supplies opaque pixels. Use a source with a
solid background and an OBS key filter if you need a cutout.

## Encoders and troubleshooting

Start with Software H.264 at 30 fps. Auto can use NVIDIA NVENC or fall
back to software. Selecting NVENC, VAAPI (Intel/AMD) or V4L2 M2M explicitly
requires compatible hardware and drivers. VAAPI supports H.264/HEVC. V4L2 M2M currently supports H.264.
`GAME_CAPTURE_VAAPI_DEVICE=/dev/dri/renderD129` selects a particular render node.
The CLI accepts `--video-encoder=vaapi` or `--video-encoder=v4l2`.
An FFmpeg encoder listing or successful initialization is not proof that a GPU
can publish usable media. Verify the received stream on the target machine.

For Wayland, the desktop must provide its ScreenCast portal and PipeWire.
Audio requires a PulseAudio-compatible service, including PipeWire-Pulse.
Destination persistence uses an unlocked Secret Service password store.
If saving fails, the app shows a warning and preserves the prior saved entry.
Use Help → Open Log Folder when reporting a problem, together with the exact
package, distro, desktop/session, source and encoder. Remove private information
before sharing logs. A covered window can still stop producing frames on some
compositors. Try monitor capture and retain the original failure in any report.

[Build portable packages](linux-portable.md) · [Build native ARM64 packages](linux-arm64.md)

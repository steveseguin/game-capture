# Portable Linux package

The portable archive reuses the Linux application and backends. It bundles Qt,
FFmpeg and their application libraries, builds on the Ubuntu 22.04 / glibc 2.35
baseline, and runs with the host's desktop, audio services and GPU drivers. It
does not install packages, require FUSE, or replace system libraries. Extract
the entire `*-portable.tar.gz` archive and run `./AppRun` inside its directory.
Keep all files together; copying just the executable is not supported.

[Portable evidence and retained failures](../native-qt/qa/linux-portable.json)
are recorded separately from the existing Linux and ARM64 DEB ledgers.

The Ubuntu 24.04 DEB uses system libraries. `VERSUS_LINUX_PORTABLE` defaults to `OFF`,
so ordinary Linux, Windows and Mac builds retain their update policy. Portable
builds accept only matching-architecture portable archives. DEB builds accept
only matching-architecture DEBs. Neither accepts a source archive as an update.
The application opens the existing Releases page; it does not install updates.

For installation and upgrades see the [Linux guide](linux-install.md).

## Build on Ubuntu 22.04

Build natively on the desired architecture (`arm64` or `amd64`). Use an isolated
Ubuntu 22.04 VM/container or a dedicated build machine. Building on a newer
distribution and bundling its libraries does not lower the glibc requirement.

```sh
sed '/^#/d; /^$/d' native-qt/tools/linux-portable-build-packages.txt |
  xargs sudo apt-get install --no-install-recommends -y
python3 -m venv .tools/portable-cmake
.tools/portable-cmake/bin/pip install cmake==3.28.4
sh native-qt/tools/build-portable-ffmpeg.sh "$PWD/.tools/portable-ffmpeg" 2
PKG_CONFIG_PATH="$PWD/.tools/portable-ffmpeg/lib/pkgconfig" \
  .tools/portable-cmake/bin/cmake -S native-qt -B native-qt/build-linux-portable \
  -G Ninja -DCMAKE_BUILD_TYPE=Release -DVERSUS_BUILD_TESTS=ON \
  -DVERSUS_LINUX_PORTABLE=ON
.tools/portable-cmake/bin/cmake --build native-qt/build-linux-portable \
  --target game-capture test_update_checker test_platform_capabilities \
  test_audio_sample_clock test_posix_ffmpeg -j 2
python3 native-qt/qa/package-linux-portable.py \
  --release --build native-qt/build-linux-portable \
  --ffmpeg-prefix "$PWD/.tools/portable-ffmpeg"
```

The CMake environment is local to this checkout. FFmpeg 6.1.6 is compiled from a
SHA-256-pinned upstream archive. RIST reuses the Mac dependency pin for librist
0.2.20, since Jammy has no `librist-dev`. Their sources ship inside the archive.
Qt and the other distribution libraries retain Ubuntu package/source versions
and copyright notices in the manifest and `usr/share/doc/game-capture`.
Portable Linux explicitly permits its bundled GPL-enabled FFmpeg/libx264 build;
nonfree bundled builds are rejected by both packaging and application preflight.
The existing DEB, Windows and Mac bundle policies are retained.
The application source archive and bundled static-dependency revision records
are emitted beside the portable archive. The Linux dependency source archive accompanies the application source.
The portable build uses pinned NVIDIA codec headers and the host GPU driver.

The packager checks native ELF architecture, portable build configuration, all
resolved library dependencies, and symbol-version requirements. It rejects a
glibc requirement above 2.35 or a GLIBCXX requirement above 3.4.30. It leaves the
loader, libc, libstdc++, libgcc and graphics driver stack on the host. Private
RPATHs and `qt.conf` locate bundled libraries and plugins without exporting an
application library path into host browsers launched from the UI. `AppRun`
selects the bundled PipeWire client modules/configuration and reports a clear
error for a different CPU architecture or an unsupported libc baseline.

## Qualification boundaries

Build, syntax and unit checks are **gates, not application testing**. Run the
same extracted archive through the packaged GUI workflow on each target:

```sh
xvfb-run -a -s '-screen 0 1600x1000x24' \
  python3 native-qt/e2e/linux-private-desktop.py \
  --reports=native-qt/qa/reports/portable-desktop --window-manager -- \
  python3 native-qt/e2e/linux-arm64-bringup.py \
  --publisher=/absolute/extracted/package/usr/bin/game-capture \
  --manifest-sha256=EXACT_MANIFEST_SHA256 \
  --reports=native-qt/qa/reports/portable-media
```

The observer verifies package hashes and invokes the manifest's `AppRun`, then
operates the real Qt GUI. An independent host FFmpeg receives and decodes
moving H.264 video and stereo audio. The workflow covers mixing, microphone
mute/unmute, Stop/restart, saved settings, Quit and capture/helper cleanup.
`linux-update-network.py` uses the same arguments for packaged update/cache
workflows, including foreign-architecture and wrong-package-format rejection.
Use observer packages from `native-qt/qa/linux-installed-desktop-packages.txt`,
plus FFmpeg, PulseAudio utilities/server and Python NumPy.

The [Linux download verification workflow](../.github/workflows/linux-download.yml)
reads the latest release with GitHub Actions' read-only token. The packaged
application still uses the public endpoint without a token. If the app shows
“Update check unavailable” and a separate request confirms GitHub throttling,
the run posts a warning and records `status: rate-limited` and `passed: false`
in the updater report. The two live lookup cases remain unverified. The workflow
still requires media playback, package integrity, cache handling and recovery
after a failed refresh. Rerun after the quota resets for full verification.
Running `linux-update-network.py` directly keeps the strict live check by default.

Qt 6.2 uses a small widget/label visibility fallback for the form-row API added
in Qt 6.4. The GUI workflow expands Audio encoding and verifies that switching
from VDO.Ninja to UDP hides the Opus row and reveals the AAC row. Older PipeWire
headers use the existing metadata IDs from `spa/param/param.h`; no capture
algorithm or backend is replaced.

X11 needs a working display and the host graphics libraries used by Qt.
Wayland window capture needs a functioning ScreenCast portal and PipeWire
service. Audio needs PulseAudio or PipeWire's PulseAudio service. Password-store
access uses the host Secret Service. Bundling clients does not supply these
desktop services. Existing backend capability handling and diagnostics remain
in use; unavailable desktop/device combinations must not be called qualified.

Check the release validation report for measured environments and limitations.

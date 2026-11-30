# macOS 0.2.69 Beta 1 verification

Apple Silicon release, 29 November 2026. The app ZIP and corresponding source archive were downloaded from the public release and checked against SHA256SUMS. The tag points to `4affaf9c0a05dcb3d8e5f6b897ab81babfa0bf9e`. The app ZIP SHA-256 is `6878f27f98abdb8516711d50530651732c741ae0eeb1b755250ca4c1ee6b76f6`. [Release and downloads](https://github.com/steveseguin/game-capture/releases/tag/macos-v0.2.69-beta.1)

## Packaged workflows

On an Apple M1 running macOS 26.4.1, the packaged app published a premultiplied Syphon source at 640×360, 30 fps with VideoToolbox H.264. Chrome 158 opened the generated VDO.Ninja viewer link and recovered alpha values of 0, 85, 170 and 255 across four source bands. After a reload that discarded the first transparency announcement, the second announcement restored the same picture. OBS Studio 32.2.2 opened the identical URL in a Browser Source and displayed the moving foreground over black and white backdrops.

All six combinations below passed the same Chrome pixel, reload and OBS composition checks. Each OBS background showed five distinct frame identities. Each Chrome reload recovered on the second announcement.

| Capture source | VideoToolbox H.264 | x264 H.264 |
| --- | --- | --- |
| Transparent window | Pass | Pass |
| Straight-alpha Syphon | Pass | Pass |
| Premultiplied-alpha Syphon | Pass | Pass |

The native OBS receiver also received the separate mask from the extracted app. Two GUI Go Live/Stop cycles delivered 742 sampled frames with zero failed frame comparisons. Both cycles checked composition on black and white and confirmed that media stopped when the user clicked Stop.

The first OBS run launched minimized and produced a blank Browser Source, including for a local color page. Relaunching OBS with its window visible rendered the local page and the published stream.

## Release checks and coverage

Apple accepted the notarization submission. The stapled app passed Gatekeeper after ZIP extraction. The source archive manifest matched all 16 packaged binaries. Minimum deployment target is macOS 14.2. This release was exercised on one M1 running macOS 26.4.1. [Earlier beta coverage, including the 14.8.9 VM and recorded-media timing](macos-0265-beta3-validation-2026-10-18.md)

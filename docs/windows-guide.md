# Windows user guide

Detailed setup and troubleshooting for the stable Windows app. For downloads and the Mac version, see the [project README](../README.md).

## Quick Start

1. [Download the Windows installer](https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-setup.exe), or choose the portable version from the release page.
2. Launch Game Capture and pick a game window, camera/webcam, or Spout2 sender.
3. Paste your guest or screen share link into **Stream / URL**. Enter the room password if prompted, check your audio and click **Go Live**. Game Capture fills in the room, label and groups and creates a stream ID if the link has none.
4. If you need a viewer link for a browser or OBS, click **Copy Link**. Use the full link. Game Capture replaces hyphens in a VDO.Ninja stream ID with underscores, so `my-game` appears as `my_game` in the viewer link. For transparent playback, follow the [alpha workflow](#alpha-workflow).

### Fullscreen games and new rounds

If switching to Game Capture minimizes your game, select its **Minimized** entry, click **Go Live** and return to the game. Capture starts when the game is back on screen.

If the game closes between rounds, open **Show advanced settings** and set **Follow game** to **After restart** before going live. Use **Add games** if replays use a separate `.exe`. Choose **Fullscreen only** to follow an approved game only while it fills the active screen.

While waiting between rounds, viewers see black. Game audio follows the selected game. A separate microphone or system audio stays live if enabled. Click **Stop** to end the stream.

### Checking your stream

Use **Test stream** to check your source privately for eight seconds. It decodes video and Opus on this PC and reports frame rate, encoding time, local delay and audio activity. The suggested settings reflect local performance. Turn off transparency for this check. To check the connection too, open the viewer link after going live.

For VDO.Ninja with H.264 and Opus, choose **File > Compare stream settings** to try different encoders, frame rates and resolutions locally. Keep the source moving. Each check takes eight seconds. Review the results and select **Apply settings** to use a recommendation. The bitrate stays the same.

Save reusable resolution, bitrate, encoder, audio and delivery settings under **Profiles**. Loading a profile keeps your selected source, microphone and destination. While live, use **View > Compact live view** for controls or **View > Viewer statistics** to compare connections.

While streaming, capture/encoder settings are intentionally locked to prevent mid-stream drift between UI and runtime state. Stop first to change advanced settings.
Logs are available via `Help -> Open Log Folder` (`%LOCALAPPDATA%\GameCapture\logs`).

The footer shows the installed version and quietly checks GitHub for a newer stable
release about once a day. It shows **You're up to date** after a successful check,
or **New version available: vX.Y.Z** with a **Releases** link that opens the project's
release overview in your default browser. Prereleases and drafts are excluded.
Failed checks show **Update check unavailable**. Check attempts and release metadata
are remembered across restarts; checks send no settings, credentials, or media.
Updates are never downloaded or installed automatically.

## Camera / Webcam Sources

The next Windows build also lists DirectShow-only sources such as OBS Virtual Camera. Start the virtual camera in OBS, then refresh the available sources. The bundled FFmpeg reader captures video only. Media Foundation keeps priority for cameras listed by both systems. For DirectShow, Game Capture requests the selected resolution and frame rate together. If the reader exits before sending video, it retries the same camera once at its default settings. The output keeps the selected size and fits the image without stretching. A slower camera can produce repeated frames.

1. Set `Video Source` to `Camera / Webcam`.
2. Choose the camera, resolution, frame rate, and `Microphone / Input` device.
3. Paste a Stream ID or VDO.Ninja URL, then go live.

Camera mode starts with **No microphone**. Select an input in the main microphone dropdown to add it; **Mute / Unmute** works while live without silencing game/app audio. Returning to **No microphone** disables microphone capture on the next session. Explicit saved microphone choices are retained. Once live, `Selected Source Preview` shows the local camera feed seen by the publisher. Microphone inputs from 8–384 kHz, mono through multichannel, and 16/24/32-bit PCM or 32-bit float are converted to 48 kHz for mixing and Opus encoding. Advanced settings can switch to system output, disable audio, or mix the microphone with another audio source. Windows can list installed virtual cameras even when their sender is inactive; Game Capture waits for a real first frame and stops startup with an actionable error instead of publishing a blank source. The same bounded error path handles disconnected cameras and cameras already owned by another app. If a device is missing, enable desktop camera or microphone access in Windows Privacy & security settings and click Refresh.

**Show advanced settings → Audio encoding** expands the optional audio controls. Audio encoding starts collapsed each time the app opens. Fresh VDO.Ninja settings use **Opus, 48 kHz, stereo, 192 kbps**, with **RED packet-loss protection enabled**. Saved choices, including RED off, are retained. Encoding changes apply on the next stream, and the controls lock while live.

- **Opus bitrate:** 6–510 kbps across both channels, excluding network overhead. Very low bitrates severely reduce fidelity and stereo separation. An authorized director can temporarily override the bitrate; releasing that override restores your selection.
- **PCM (experimental):** uncompressed signed 16-bit audio, 48 kHz mono (768 kbps) or 32 kHz stereo (1,024 kbps), excluding overhead. Stereo is filtered and resampled from the 48 kHz mix to match VDO.Ninja's PCM viewer negotiation. Bitrate is fixed by the format. Use the generated viewer link in Chrome; receivers that select Opus receive an Opus fallback. Select Opus for Firefox: the PCM viewer link is not supported there. A remote bitrate override affects that fallback only.
- **RED (experimental, Opus only):** sends the preceding audio packet alongside the current packet when the receiver selects RED. This roughly doubles audio bandwidth and can recover isolated packet loss. It does not repair clipping, capture glitches, or long outages. Receivers that decline RED get plain Opus. PCM+RED is not enabled because the current VDO.Ninja PCM viewer path does not negotiate it.
- **Channels:** mono, stereo or **6 channels (experimental)**. See [six-channel status and validation](six-channel-audio-2026-10-20.md). If Windows rejects six-channel app audio capture, Game Capture retries stereo and reports the fallback. The stream keeps its six-channel layout, with this source occupying the front left/right channels and its other channels silent.

For headless publishing, use `--audio-bitrate-kbps=128 --audio-channels=mono` (or `stereo`, or the experimental `6`), or `--audio-codec=pcm`. Six-channel mode requires Opus. VDO.Ninja Opus enables RED by default; `--no-audio-red` disables it and `--audio-red` explicitly enables it. Combining PCM, six channels, or an external output with explicit `--audio-red` is rejected. External outputs do not enable RED automatically. GUI publishing uses saved settings.

Use the app's generated share link to preserve the selected channel mode in browser playback. Its `stereo` parameter configures the receiver; `ab=510` allows the receiver to accept the supported bitrate range, while the publisher sends at your selected bitrate. Older links may play stereo streams as mono.

### Route a Windows audio interface

Select one **Microphone / Input** device. Shared Windows inputs use the channel count shown in Windows Sound settings. **ASIO** entries open the installed driver directly at its current rate and preferred buffer size. Listing the devices leaves them closed. To send only the interface, choose **Selected microphone/input** under **Audio Source**.

**Changes on main after 0.2.71.** Choosing **No audio** clears the microphone in the Windows app. Selecting a device while audio is off changes the primary source to **Selected microphone/input**. Selecting an input alongside system or app audio still mixes the two. Returning to Window capture keeps a disabled microphone off. For Windows Chunkcast, **Mic Gain** also controls a mic-only stream. Check this level when upgrading. For older profiles with the microphone explicitly selected as primary, the app uses the lower of the two gains when you first select Chunkcast.

Mono and stereo now have one and two routing slots respectively. For a multichannel interface the default is input 1 for mono or inputs 1 and 2 for stereo. Check your routing before going live if you previously relied on all inputs being mixed. A one-channel mic feeds both sides of stereo by default. Choose **Reset** and **OK** to restore automatic mono or stereo routing. Maps are saved separately per device and channel mode. Existing six-channel maps are retained.

1. Open **Show advanced settings → Audio encoding** and select the channel count.
2. Open **Route inputs and check levels**. Each row sends one device input to one output. Select **None** for silence. You can use the same input on more than one row.
3. In 0.2.71, the dialog opens the selected input for local preview automatically. Choose inputs by number or by the name supplied by the ASIO driver. Click **Stop preview** to release the device. Missing inputs stay silent.
4. Check one input at a time using the preview meters. Preview shows levels before stream gain and mute. If all selected ASIO inputs stay below −60 dB for three seconds, preview suggests checking the signal path.
5. Click **OK** to save this device's routing. Switching to stereo leaves the six-channel map saved. Game or system audio mixes separately. In 0.2.71, the six live meters under **Audio Sources** show the mixed output after gain, mute and limiting.

For headless use, find the device ID with `--list-sources=audio-inputs`. Add `--audio-source=none --microphone-device="<device ID>" --audio-channels=6 --microphone-map=7,8,1,2,3,4` to your publishing command. The explicit device enables microphone capture separately from app audio. Use one number per output, from 0 (silence) through 256. On main, use `--audio-channels=2 --microphone-map=7,8` for stereo or `--audio-channels=1 --microphone-map=3` for mono.

ASIO input is experimental. It uses the [cwASIO](https://github.com/s13n/cwASIO/tree/a7f1080f3b38df6cd750ffc042f883a24d17ad5d) interface headers and supports little-endian 16-, 24- and 32-bit integer or 32-bit float inputs. Drivers registered for the computer or the current Windows user appear once per driver ID. A registered driver may be listed while its hardware is unplugged. If the meters stay dark, check the selected inputs in the driver's control panel. For example, ASIO4ALL can be listening to an unused Line In while Windows audio plays through Digital Output. When a running driver requests a reset or changes its rate or buffer size, Game Capture tries to reopen that same driver. Expect a brief audio interruption. If the driver stops delivering buffers without a reset, you’ll see a warning. Check the interface and restart capture if needed. On main, an ASIO driver that fails to open at startup or after a reset is retried until capture stops. Sound can resume automatically when the interface returns. The app does not substitute the default microphone.

**ASIO rate warning.** A driver can keep the meters moving while delivering too few audio samples. If preview or the live audio banner reports an unexpected rate, stop capture and close other apps using the interface. Set the buffer size and sample rate in the driver's control panel, then reopen preview and check the sound. The warning clears when the rate stabilizes. Game Capture leaves the driver's settings alone.

**Scarlett Solo after driver installation.** If **ASIO - Focusrite USB ASIO** appears but reports `ASIO initialization failed`, stop any active recording and close apps using the interface. Unplug the Solo's USB cable, wait five seconds and reconnect it. Reselect the USB driver and start preview. On the Solo 3rd Gen, this brought up **Input 1** and **Input 2** at 48 kHz. If Windows still requests a restart, save your work before restarting. A quiet preamp can sometimes cross the −60 dB warning threshold. Use a known signal on each input to verify routing.

## Additional output destinations

**Show advanced settings → Output** selects one destination. VDO.Ninja remains the default; other output settings appear only when selected. The active external destination stays visible when advanced settings are collapsed. Each protocol remembers its own settings, and Windows protects the saved destination profiles, including URLs and credentials, with the current user's encryption key.

| Output | Destination | Media |
| --- | --- | --- |
| VDO.Ninja | Existing stream ID / room workflow | Existing codec choices, including experimental PCM / RED |
| Chunkcast | Automatically generated viewer link | H.264 with optional AAC, or audio-only Opus |
| WHIP | Complete HTTP(S) publishing endpoint; optional bearer token | H.264 + 48 kHz Opus, mono or stereo |
| SRT | `srt://host:port`, optional stream ID and passphrase | H.264 + 48 kHz AAC in MPEG-TS; caller mode |
| RTMP / RTMPS | Server URL and optional stream key, or a complete publishing URL | H.264 + 48 kHz AAC in FLV |
| UDP / MPEG-TS (LAN) | `udp://receiver:5000` | H.264 + 48 kHz AAC in MPEG-TS; no server needed |
| RIST | `rist://receiver:8194` | H.264 + 48 kHz AAC in MPEG-TS; Main profile with packet recovery |
| RTSP / VRChat (TCP), RTSP (UDP) | RTSP publishing URL; TCP also accepts `rtspt://` | H.264 + 48 kHz AAC over RTP |

For a one-time broadcast, select **Chunkcast**, click **Go Live**, then **Copy Link**. Share the entire link, including everything after `#`. The player uses it to verify the broadcast. No account, server or room setup is needed. Use **Switch source** during a broadcast to keep the link. On Windows, check **Stereo inputs** in advanced settings before starting. Chunkcast uses the device's stereo route even if you chose mono or six channels for VDO.Ninja. Browsing or refreshing video sources keeps the current microphone selection and Mute available. When you browse Spout senders during a broadcast, the app saves a different sender only after **Switch source** succeeds. If you started with window audio, it follows the selected window, drops out on Camera or Spout, and returns when you switch back to Window. A microphone you added stays active unless muted. Stopping and starting creates a new link.

**On main after 0.2.71**, an audio-only Chunkcast broadcast sends silence while the selected input is unavailable. Check the input warning and levels even if the link is live. Audio resumes when the device delivers samples. If H.264 Auto changes encoders during a video broadcast, viewers can briefly pause while the player reconnects on the same link.

Turn on **Extended recovery** in Advanced settings if viewers prefer a longer pause to skipping ahead after a brief outage. For headless publishing, add `--chunkcast-extended-recovery` to `--output=chunkcast`.

Choose **No audio** with no microphone for video only, or select an audio input and check **Audio only**.

For VRChat, see the [RTSP publishing and viewing guide](rtsp-vrchat-output.md). A server is required; its viewing URL can differ from its publishing URL. RTSP uses the same bounded FFmpeg output path as RTMP/SRT, preserving capture timestamps and reconnecting with fresh media.

WHIP, SRT, RTMP and RTSP require a receiving endpoint/server; UDP and RIST can go directly to a listening receiver. They use H.264 without an alpha track; returning to VDO.Ninja restores your existing codec selections. Expand **Audio encoding** for Opus bitrate or AAC bitrate (32–320 kbps, default 192), and mono/stereo. AAC bitrate is displayed as a target. SRT latency defaults to 200 ms and can be adjusted from 20–8,000 ms. Higher latency gives SRT more time to recover lost packets. An optional SRT encryption passphrase needs 10–79 bytes.

RTMP/SRT use the bundled FFmpeg for audio encoding and output. Audio and video keep their capture timestamps through the output path. A lost connection retries automatically with fresh media and a keyframe; changing the encoded dimensions restarts an RTMP/SRT session. WHIP supports endpoint-provided ICE servers, bearer authentication, HTTP 307/308 redirects, complete ICE offers and session deletion on stop. Credentials are withheld from redirects to a different origin, and HTTPS cannot redirect to HTTP. HTTPS/RTMPS certificate validation remains enabled. Room controls and VDO.Ninja viewer links apply to VDO.Ninja output.

WHIP also exposes **ICE Mode** in advanced settings. **Relay Only** requires the endpoint to advertise a TURN server and prevents a direct publishing connection. Leave it on **Auto** for ordinary use. Recovery from an abrupt outage takes time: receivers that send regular feedback are monitored for a learned 15–60 second timeout; other receivers use normal ICE failure detection.

Headless examples (add your normal source, resolution and audio-source arguments):

```powershell
game-capture.exe --headless --output=chunkcast
game-capture.exe --headless --output=whip --output-url=https://server.example/live/whip --output-token=TOKEN
game-capture.exe --headless --output=srt --output-url=srt://server.example:8890 --srt-stream-id=publish:my-stream --srt-latency-ms=200 --aac-bitrate-kbps=192
game-capture.exe --headless --output=rtmp --output-url=rtmps://server.example/live --output-key=STREAM_KEY --audio-channels=stereo
game-capture.exe --headless --output=rtsp --output-url=rtsp://server.example:8554/live --aac-bitrate-kbps=192
```

Use `--srt-passphrase=...` when the SRT receiver requires encryption. Command-line credentials can be visible in the local process command line; the GUI stores credentials in encrypted profiles. External outputs reject PCM, RED and non-H.264 CLI selections. Authentication or negotiation errors from WHIP stop headless publishing with exit code 3; transient network failures retry until stopped.

Playback delay and synchronization also depend on the receiving server and player. WHIP recovery uses receiver feedback when available, otherwise ICE failure detection; abrupt outages can take tens of seconds to recover. See the [packaged output validation report](external-output-validation-2026-10-10.md) and [release qualification](release-qualification-0.2.62-2026-10-10.md) for measurements and coverage limits.

For OBS, a native **Media Source** using your receiving server's RTSP playback URL is a tested option. Our OBS 32.2.2 browser source produced an audio discontinuity when returning from silence, including with audio generated directly inside OBS without Game Capture. The native media receiver passed the recorded audio checks. Browser-source A/V alignment may also need a measured OBS Render Delay filter; it does not fix the audio discontinuity. Measure your own receiver delay and synchronization before a live production.

## Spout2 / VTuber Sources

Game Capture can publish a local Spout2 sender from VTube Studio, Warudo, VSeeFace, VNyan, and other Windows avatar or graphics apps. This avoids capturing the app's controls and preserves transparent pixels for the alpha or chroma workflow.

1. Enable Spout or Spout2 output in the source app and keep it running.
2. In Game Capture, set `Video Source` to `Spout2 (avatar apps)`.
3. Select the sender, enter the VDO.Ninja stream or room details, and go live.
4. For transparency in a browser or OBS Browser Source, use H.264 with browser alpha enabled (Game Capture **0.2.68+** and VDO.Ninja **v31.5+**). The OBS plugin's native alpha mode and `Alpha Background -> Chroma background` remain available; see the [alpha workflow](#alpha-workflow) for setup.

Spout2 carries video only. Game Capture defaults Spout2 sources to no audio, so choose an output mix or microphone separately when needed. If the sender is missing, enable its Spout output and refresh the list. If it appears but renders black, configure Game Capture and the sender app to use the same GPU in Windows Graphics settings.

**Remembering the sender in 0.2.71.** When you reopen Game Capture in Spout2 mode, it waits for the exact sender name you chose. A similarly named sender stays unselected. Select a different sender to replace the saved choice. You still need to click **Go Live**.

**Checking sync.** If you added `-delay 0` as a workaround for FFmpeg NVENC, remove that override. The low-latency H.264 and HEVC defaults already set it. Leave **FFmpeg Options** empty to use the [low-delay defaults for NVIDIA, Intel and AMD](windows-encoder-followup-2026-12-23.md). Check a short recording at the receiver using a visible event with a matching sound. If the picture still lags, try **Prefer newest frame** and check motion as well. The source app and receiver can each add delay.

See the [Game Capture and Spout2 setup guide](https://docs.vdo.ninja/guides/using-game-capture-with-vdo.ninja) for the receiver choices and troubleshooting steps.

## Local Control

For same-user automation and local issue collection, the compiled app can expose an opt-in loopback JSON API with `--local-control`. It provides diagnostics, recent logs, source discovery, issue-report export, stop, and quit commands. See the [local control API reference](local-control-api.md).

An optional [MCP bridge for AI assistants](ai-control.md) adds structured launch, status, monitoring, source discovery, recovery, and firewall inspection tools. It works with the packaged app and avoids screen scraping for routine control and diagnosis.

The Windows installer adds an inbound UDP firewall rule for its installed executable. Portable copies do not add a rule; see [firewall verification](ai-control.md#windows-firewall) when diagnosing direct-connection problems.

## Compatibility window capture

In 0.2.71, window statistics show the output frame rate and the number of frames **captured** each second. The output can repeat a frame while waiting for the window to update. A static window can have a low capture rate, and two captured frames can show the same picture. See the [Windows validation results](windows-incoming-issues-2026-12-25.md) for a moving-window example.

If Windows rejects a selected window with `CreateForWindow` error `0x80070057`, or returns an empty capture surface, Game Capture automatically tries compatibility capture. It captures the selected top-level window at up to 30 FPS and shows a compatibility notice when it starts. Keep the player visible and restored, with transparency disabled. Capture exclusion still applies. Child windows are rejected because they can include their parent's picture; refresh the list and select the player's main window.

Some video renderers cannot supply a picture through this path. If the player controls appear but the picture is blank, try another renderer in the player. DVBViewer's **EVR Custom** renderer passed packaged-app playback checks using a local video file. Direct DVB Dream capture and the original reporter's TV setup remain unverified. This fallback addresses the capture-start failure; it does not establish which window or renderer caused the original report.

If capture cannot start or the player stops responding, the error now includes the capture failure details. Restore the player's main window, refresh the source list, and try again.

### DVB Dream: verified local-player workaround

If DVB Dream's window captures its controls but not the video, send its channel to VLC on the same computer and capture VLC:

1. In DVB Dream, open **Options → Preferences → LAN Streaming**. Set **Client** to `127.0.0.1`, **Port** to `1234`, and **Buffer size** to `1316`. Enable **Active** and **PAT Override (selected channel only)**; leave **Send all channels (whole TS)** disabled. Click **OK**.
2. In [VLC](https://www.videolan.org/vlc/), choose **Media → Open Network Stream**, enter `udp://@127.0.0.1:1234`, and click **Play**. Keep its video window restored.
3. In Game Capture, select the VLC window and go live normally.

This video path passed end-to-end on the review build with DVB Dream 3.7.2 Trial, VLC 3.0.24, and moving synthetic video received in VDO.Ninja Chrome. The trial's previous buffer value of `18432` did not produce usable VLC playback in this run; `1316` did. The input was a local transport-stream file, so this does not qualify a physical tuner or TV audio synchronization. Direct DVB Dream window capture remains unqualified. VLC was muted for this video check; audio needs separate configuration and verification.

## Logs and Crash Reports

If a game closes while you browse windows, open Game Capture before starting the game. Choose **Window** and uncheck **Previews** beside **Refresh**. Game Capture remembers this setting. You can still select the game by name and use **Test stream** or **Go Live**.

For one launch, double-click **Start without previews.cmd** if included in your ZIP, or run `game-capture.exe --no-window-previews` (0.2.72 or newer). This leaves the saved setting unchanged.

- Runtime logs are written to `%LOCALAPPDATA%\GameCapture\logs\game-capture-debug.log`.
- On Windows, hard crashes write best-effort reports to `%LOCALAPPDATA%\GameCapture\crashes`.
- Open **Help > Support Report** to review and copy a summary after an error or restart. Include what you were doing when the problem occurred. Game Capture can report its own crashes. If another app closes, check that app's crash report.
- Share raw logs, crash summaries and memory dumps privately only when needed. They may contain personal information or connection details.

## Alpha Workflow

In Game Capture 0.2.69 or newer, enable **Sender uses premultiplied alpha** in advanced settings if your Spout sender outputs premultiplied color. In headless mode, use `--spout-premultiplied` with `--source=spout`. Straight alpha is the default. With 0.2.68, select straight alpha in the sending app when available.

Follow the [illustrated transparency guide](https://steveseguin.github.io/game-capture/transparency-guide/) for Spout2, browser playback, and OBS Browser Source setup.

Browser transparency requires **Game Capture 0.2.68+** and **VDO.Ninja v31.5+**. The guide includes screenshots, OBS settings, and troubleshooting. The OBS plugin's native mode remains available as an alternative.

### Codec compatibility and performance

On main, H.264 Auto and NVIDIA use FFmpeg when selecting NVIDIA hardware to avoid the reported Media Foundation warm-up crash. Auto can try another encoder if NVENC fails, including when the helper cannot restart midstream. If the hardware H.264 helper restarts three times within 20 seconds, Auto tries software H.264 to break the restart loop. This can increase CPU use. If a hardware HEVC or AV1 helper cannot restart, Auto tries other encoders for the same codec. If none work, or you explicitly selected the failed encoder, the app reports the failure and stops the stream. Use **FFmpeg NVENC (Advanced)** for custom FFmpeg options on VDO.Ninja. With the external encoder, a joining viewer or a viewer recovering from loss may wait for the next scheduled keyframe, normally up to one second. On 0.2.71, if **Go Live** crashes with H.264 and Auto or NVIDIA, open **Show advanced settings** and change **Encoder** to **FFmpeg NVENC (Advanced)**. Include your GPU model and driver version in the issue. Share logs and crash dumps privately.

The OBS plugin v1.1.68 native receiver supports H.264 and VP9. HEVC/AV1 encoding availability does not imply that this receiver can play them. Hardware codec support depends on the GPU and driver; check the selected encoder and runtime log instead of assuming a hardware path is active.

For **Software** with **HEVC**, Game Capture uses the Kvazaar encoder in the bundled FFmpeg. A custom FFmpeg installation still needs libx265. Verify that your intended receiver can decode HEVC before going live.

Explicit NVENC/QSV can fall below 30 FPS at 4K on the reviewed host. Auto/H.264 passed 4K30 there, but that result is not a guarantee for other hardware. See the [encoder/settings review](obs-encoder-settings-validation-0.2.56-2026-09-07.md) for measured results and the [0.2.70 Windows verification report](release-0.2.70-windows-validation.md) for coverage of this release.

VP9 alpha is CPU-encoded and software-heavy because Game Capture encodes both the color video and a second alpha video track. The default VP9 settings already use libvpx realtime mode with the fastest `-cpu-used 8` setting. If the encoder overloads, lower output resolution/FPS first; `1080p30` or `720p60` are safer starting points than `1080p60`. Advanced users can use `FFmpeg Options` to override output options; for example, `-g 30 -keyint_min 30` can reduce all-keyframe cost, but recovery after packet loss or late joins may be slower.

## Streaming defaults, direct receivers and microphones

For audio dropouts during a VDO.Ninja video stream, try adding `&buffer=400` to the **viewer** URL and reload it. Replace any existing `buffer` value. Try `&buffer=200` if monitoring delay matters and losses are brief. In [local loss experiments](windows-packet-loss-2026-12-27.md) with Chrome 143 and a pre-release Windows build, both settings recovered short audio bursts. At 12 Mbps, 400 ms kept audio intact during combined audio and video loss where 200 ms left gaps. Video still froze. Rehearse with your actual connection and publisher version.

If viewers see glitches during sudden scene changes, try **Advanced > Video pacing** for VDO.Ninja. This optional setting spreads video packets over a few milliseconds and can add delay. Use `--video-pacing` for headless publishing. Hover over the live media stats for reported loss, resends and pacing delay.

These VDO.Ninja options are off by default. **Prefer newest frame** is also available for Chunkcast video. Each destination remembers its own setting. With `--chunkcast-audio-only`, the CLI warns and ignores `--fresh-frames` so existing scripts keep streaming. The MCP planner rejects this combination before launch.

| Option | When to try it | Headless flag |
| --- | --- | --- |
| Prefer newest frame | Try this if video lags behind audio. Skipping older frames can make motion less smooth. | `--fresh-frames` |
| Protect audio | Limit video resends and combine repeated keyframe requests when audio breaks up. Some video may take longer to recover. | `--protect-audio` |
| Per-viewer quality | Switch a struggling direct H.264 viewer to 360p while others stay at full quality. With one viewer, this only activates under severe loss. Requires a stream above 360p and 2 Mbps. On Windows the extra encoder adjusts its bitrate as the connection changes. It uses extra CPU. | `--viewer-fallback` |
| Adaptive bitrate | Let a compatible Windows H.264 encoder lower its target during sustained congestion across all high-quality viewers, then restore it gradually. Live bitrate limits and adaptive bitrate need a compatible Media Foundation encoder. They are unavailable with FFmpeg, including when Auto picks NVIDIA on main. | `--adaptive-bitrate` |
| Video FEC | Send extra recovery packets to compatible H.264 viewers during light loss. Allow extra upload bandwidth. If a viewer asks for a missing recovery packet, Game Capture pauses new recovery packets for that viewer for five seconds. On main, a burst of retransmission requests can trigger the same pause. Retransmissions continue. Leave FEC off unless playback measurements on your link show a benefit. See the [0.2.71 results](release-0.2.71-windows-validation.md). | `--video-fec` |

New streaming sessions default to **4,000 kbps video**. The encoder ceiling follows the selected target instead of allowing an extra 4,000 kbps. Saved bitrate choices and explicit CLI/API overrides are retained. This is a video encoding target, not a total upload cap: audio, transport headers, retransmissions and extra VDO.Ninja viewers add traffic. Independent Studio recording keeps its separate quality settings. Higher streaming bitrates remain in advanced settings.

**UDP / MPEG-TS (LAN)** and **RIST** are under advanced Output settings. Both carry H.264 video and AAC audio using the bundled FFmpeg worker. They also accept `--output=udp` / `--output=rist` and `--output-url=...` in headless capture. Start a receiver first, for example:

```powershell
# Sender URL: udp://RECEIVER-IP:5000
ffplay -i "udp://0.0.0.0:5000?fifo_size=8192&overrun_nonfatal=1"
# Sender URL: rist://RECEIVER-IP:8194; use matching 200 ms buffers
ffplay -buffer_size 200 -i "rist://@0.0.0.0:8194"
```

OBS Media Source and VLC can receive the MPEG-TS UDP stream. UDP provides no loss recovery or delivery acknowledgement; a Live status means the sender is transmitting. RIST uses Main profile and a configurable recovery buffer (20–8,000 ms, 200 ms UI default). Match the receiving buffer to the sender. This RIST integration does not configure encryption; use a trusted link/VPN or choose SRT with a passphrase. See the [FFmpeg protocol documentation](https://ffmpeg.org/ffmpeg-protocols.html#rist) for receiver options. The receiving application can add startup buffering of its own.

Standalone capture starts with **No microphone**, including when switching to Camera. Choosing a microphone enables it; the adjacent **Mute / Unmute** button stays usable while live and preserves the selected gain. Muting gates microphone samples before primary/additional routing, so it covers microphone-only audio and a microphone mixed with game audio. It does not stop the device; choose **No microphone** before the next capture to avoid opening it. Microphone selection and mute state are saved. Studio mixer microphones remain explicit sources with their existing per-track Mute buttons; the standalone microphone controls are disabled for Mixer program.

**AMD AMF** explicitly uses FFmpeg's AMD encoder instead of requiring an AMD Media Foundation encoder registration. Its defaults select low-latency CBR, balanced quality and a single queued frame; H.264 disables B-frame reordering and forces true IDR keyframes at the requested GOP interval (at most one second in low-latency mode). The H.264 pipeline preserves AMD's live headers without injecting stale initialization headers that caused RTMP/RTSP/SRT reconnect loops. Settings follow [AMD's AMF guide](https://github.com/GPUOpen-LibrariesAndSDKs/AMF/wiki/AMF-Encoder-Settings-and-Tuning-in-FFmpeg) and the [FFmpeg AMF implementation](https://github.com/FFmpeg/FFmpeg/blob/master/libavcodec/amfenc_h264.c). Explicit AMD selection fails visibly when unavailable. See the [Radeon 780M playback and profiling results](amd-streaming-validation-2026-10-14.md), including capture-cadence and packet-loss limits.

Process audio capture prefers the default output device's sample rate when Windows does not report a process-loopback format. Missing or invalid device information uses 48 kHz. Rates such as 22.05 kHz that require fractional frames in a 10 ms capture buffer also use 48 kHz, avoiding periodic silent buffers observed with Windows process capture. If Windows rejects another rate, capture retries once at 48 kHz with a fresh audio client. Native microphone formats keep their normal conversion path. Mixed/output audio remains 48 kHz; no Windows device setting is changed.

Software H.264 on Windows uses Media Foundation, rather than x264. Its default now favors low encoding complexity and uses at most four encoder workers (at most half the logical processors, minimum one). Native H.264 explicitly requests CBR with a one-second encoder buffer; hardware-specific FFmpeg encoders keep their low-latency settings. Encoder rate control is not a network pacer or a total upload limit.

Fresh window-capture settings use **1280x720 at 60 fps** with hardware-first Auto encoding. Camera capture retains its separate **1080p30** default; Desktop Studio's new-show canvas remains **720p30**. Higher resolutions/frame rates and custom bitrates remain under Advanced; saved selections are preserved, including previously saved 12 Mbps values. **Standard (4000 kbps)** is the new streaming default, with **Economy (2500 kbps)** retained for smaller upload budgets. Software encoding cannot guarantee spare CPU during a demanding game; 720p30 is the lighter manual option. Independent local recording and guest-return streams add their own encoding work.

In **Advanced → Resolution**, select 1440p, 4K or portrait presets, or type a custom size such as `3440x1440`. Width must be an even number from 160 to 3840; height must be even and from 90 to 2160. Valid custom sizes survive restart. Incomplete or invalid edits preserve the last valid saved size and cannot start a stream. Camera capture retains its separate device-mode selector.

Native WHIP publishing now uses negotiated video RTX/NACK/PLI, bounded repair history and paced video packets. Its repair bandwidth allowance replenishes continuously, avoiding one-second repair blackouts after reordered-packet bursts. Ordinary VDO.Ninja calls retain their existing transport policy. The local diagnostics API exposes negotiated recovery capabilities and retransmission/cache-miss counts. See [validation and receiver limitations](amd-streaming-validation-2026-10-14.md).

Packaged measurements, CPU contention results and remaining hardware limits: [encoding defaults validation](encoding-defaults-validation-2026-10-14.md).

Auto also tries AMD AMF before software when an AMD adapter is present but no usable hardware Media Foundation encoder is available. Select **AMD AMF** in Advanced to choose AMD specifically on a mixed-GPU system. See the [RX 9060 XT application and fallback validation](radeon-rx9060xt-validation-2026-10-16.md).

## AMD codec validation

See the [RX 9060 XT codec results](radeon-codecs-2026-10-16.md) for H.264/AV1
hardware playback, VP9 software behavior and HEVC receiver limitations.

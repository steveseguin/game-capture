# Local Control API

Game Capture can expose an opt-in loopback HTTP JSON API for same-user automation, local LLM agents, and issue collection tools.

The server is disabled by default. When enabled, it binds only to `127.0.0.1`, writes a discovery file, and requires a bearer token for every endpoint except `/health`.

On current `main`, the server saves discovery files, exported diagnostics and issue reports with owner-only access. Windows requires a destination that supports persistent access control lists, such as a local NTFS directory. On Unix the file mode is `0600`. Replacing a file applies the same restrictions. Files from earlier versions keep their existing permissions until replaced.

Each connection handles one HTTP/1.0 or HTTP/1.1 request and closes afterward.
Connections have a 10-second absolute deadline, including incomplete requests and
slow readers; at most 32 are active. Requests are limited to 1 MiB including
headers, with a separate 16 KiB header limit. Transfer-Encoding and duplicate
framing/authentication headers are rejected. Use a fixed Content-Length for JSON
bodies, measured in UTF-8 bytes. Normal fragmented requests are supported.

### Optional desktop controls

Start the GUI with `--local-control-ui` for [in-app controls](ai-control.md#control-the-app-without-moving-the-mouse). Use `--local-control-ui=background` for an offscreen session with temporary settings. Both enable local control. Check `GET /schema` for `/ui` before use.

Authenticated `GET /ui` returns the current controls, choices and enabled states. Send one change at a time to `POST /ui`, such as `{"control":"advanced","value":true,"confirm":true}`. The special request `{"control":"screenshot","confirm":true}` returns a base64 PNG in `png`. It can include source previews. Ordinary `--local-control` and headless sessions omit these endpoints.

## Find a source before launch on Linux

Run `game-capture --list-sources=windows --temporary-settings` or substitute
`./AppRun` for the portable archive. Use `cameras` or `audio-inputs` for other
devices. Pass the exact returned ID as `--source-id=ID` with `--headless`.
For a window with a positive process ID, adding `--source-pid=PID` rejects a
window now owned by another process. Wayland uses a portal chooser.
Discovery defaults to `$XDG_DATA_HOME/GameCapture/control.json` or
`~/.local/share/GameCapture/control.json`.

## Find a source before launch on Windows

From a Windows package that includes the [MCP bridge](ai-control.md), run this in PowerShell to list windows without starting capture, opening the GUI or enabling HTTP.

```powershell
$result = .\game-capture.exe --list-sources=windows | ConvertFrom-Json
$result.sources | Select-Object id, processId, name, executableName
```

The command returns one UTF-8 JSON object. You can also request `cameras`, `spout` or `audio-inputs`. The source fields match the corresponding HTTP endpoints.

Only use exact selectors when the executable returns `exact_source_id: true`. Older builds can ignore unknown flags and select the first available source. For headless capture, pass the chosen video `id` unchanged as `--source-id=ID` with `--source=window`, `--source=camera` or `--source=spout`. For windows, include `--source-pid=PID` from `processId` to reject a handle now owned by another process. If the match fails, list sources again.

## Enable

Command-line flags:

```powershell
game-capture.exe --local-control
game-capture.exe --local-control-port=47631 --local-control-token=my-token
game-capture.exe --local-control-discovery=C:\Temp\game-capture-control.json
```

Environment variables:

```powershell
$env:GAME_CAPTURE_LOCAL_CONTROL = "1"
$env:GAME_CAPTURE_LOCAL_CONTROL_PORT = "47631"
$env:GAME_CAPTURE_LOCAL_CONTROL_TOKEN = "my-token"
$env:GAME_CAPTURE_LOCAL_CONTROL_DISCOVERY = "C:\Temp\game-capture-control.json"
```

If no token is supplied, the app generates one. If no port is supplied, the OS chooses a free loopback port.

A valid `--local-control-port` overrides `GAME_CAPTURE_LOCAL_CONTROL_PORT`,
including `--local-control-port=0`, which explicitly requests an OS-assigned port.

Default discovery path:

```text
%LOCALAPPDATA%\GameCapture\control.json
```

Default report path:

```text
%LOCALAPPDATA%\GameCapture\reports
```

In the Mac development build, the corresponding paths are
`~/Library/Application Support/GameCapture/control.json` and
`~/Library/Application Support/GameCapture/reports`. Mac logs are under
`~/Library/Logs/GameCapture`. Diagnostics include `platform_capabilities`;
`can_publish: false` with an `unavailable_reason` means this build has no working
publisher backend, rather than merely having no discoverable sources. The Mac
development build reports window capture, encoding, and app/system audio available.
`microphone_capture` is available, while `communications_audio_capture` remains false;
camera capture is implemented and Spout remains unavailable. Input discovery exposes stable device IDs and native
format metadata. `platform_permissions.microphone` reports `granted`, `denied`,
`restricted`, or `not_determined` without prompting. `platform_permissions.camera` uses the same states. Camera discovery returns native stable IDs; `--source=camera --camera-id=ID` selects an exact device and fails without substitution when it is absent. `platform_permissions.screen_recording` reports
`granted` or `not_granted` without triggering a permission prompt.

Mac `system` diagnostics include native system-wide `cpu_percent`,
`memory_total_bytes`, `memory_used_bytes`, and `memory_percent`. CPU needs two
samples before it becomes available. Memory usage estimates physical memory less
free/inactive pages; it is not Activity Monitor's memory-pressure measurement.
Sampling is cached for 250 ms. Unavailable percentages remain negative.

For an isolated GUI session, `--temporary-settings` uses defaults without reading
or writing the saved UI preferences or update cache. Normal launches retain their existing settings behavior.
`--settings-dir=/absolute/directory` instead persists GUI preferences in an isolated
INI directory and keeps `update-check.ini` there; it cannot be combined with headless mode or `--temporary-settings`.
Mac output profiles, including URLs and tokens, are stored in Keychain with only an
opaque reference in the preference file. Mac builds expose VDO.Ninja, WHIP and
the bundled FFmpeg destinations; external outputs use the existing redacted
`output` diagnostics and session lifecycle.

Crash reports:

```text
%LOCALAPPDATA%\GameCapture\crashes
```

Crash reports are best-effort Windows artifacts written after hard crashes. They include a small `.json` summary and a `.dmp` minidump when dump writing succeeds.

## Discovery

If instances share a discovery path, the latest successful writer is discoverable.
Closing an older instance preserves the newer instance's discovery file. Use a
different `--local-control-discovery` path for each instance when automating
multiple publishers. Closing the latest instance does not restore an older entry.

Each concurrently running publisher has its own log. The first publisher uses
`game-capture-debug.log`; additional publishers use a UUID suffix. Read the `path`
returned by `/logs/recent` to locate that instance's log. Its issue reports and
crash reports reference the same log.

Read the discovery file to find the current port, base URL, token, and supported endpoints:

```powershell
$control = Get-Content "$env:LOCALAPPDATA\GameCapture\control.json" | ConvertFrom-Json
$headers = @{ Authorization = "Bearer $($control.token)" }
Invoke-RestMethod "$($control.base_url)/health"
Invoke-RestMethod "$($control.base_url)/schema" -Headers $headers
```

## Endpoints

Unauthenticated:

- `GET /health`

Authenticated:

- `GET /schema`
- `GET /diagnostics`
- `GET /sources/windows`
- `GET /sources/cameras`
- `GET /sources/spout`
- `GET /sources/syphon` (macOS only)
- `GET /sources/audio-inputs`
- `GET /logs/recent?lines=250`
- `POST /commands`

`/logs/recent` defaults to the latest 250 lines. Only the `lines` query parameter
changes that limit; unrelated query parameters are ignored. Numeric limits are
clamped to 1–2000.

On macOS, Syphon sources use an exact server-generation UUID as `id`. A restarted
sender gets a new UUID even when its name is unchanged. Dimensions are unknown
until capture starts and are then available in diagnostics. Select Syphon in the
GUI or use `--source=syphon --syphon-server=<UUID>`; an exact, unique sender name
is also accepted by the CLI. Ambiguous names and missing senders fail without
selecting a replacement. `--syphon-alpha=straight|premultiplied` describes the
input pixels; it does not enable the separate OBS alpha output workflow.

Mac diagnostics include `macos_media_activity_active`: whether a capture encode
worker currently holds the scoped user-initiated activity that prevents App Nap
during publishing. It is false before capture and after Stop. This activity
allows idle display and system sleep; it does not change system power settings.

Mac diagnostics also include `syphon_readback` for the most recent capture
generation. `active` reports whether it is running. `gpu_copies` counts completed
GPU readbacks, `verified_frames` counts accepted pairs of identical owned copies,
`mismatched_copies` counts disagreeing comparisons, and `deferred_frames` counts
iterations that exhausted the bounded copy attempts without agreement. A
disagreement can simply mean the sender advanced between copies; it is not a
count of corrupted output frames. Counters reset when a capture generation
starts and remain available after Stop. A deferred read retains the previous
verified image and retries; three seconds without a stable copy stops capture
with an actionable error. When the sender pauses publication, the verified
image remains paced without additional GPU readback.

Audio-input source objects include `sampleRate`, `channels`, `bitsPerSample`,
`validBitsPerSample`, `floatingPoint`, and `isDefault` alongside the device
`id` and `name`.

Authentication header:

```text
Authorization: Bearer <token>
```

`X-Game-Capture-Token: <token>` is also accepted for simple local clients.

Requests must use fixed-length bodies (`Content-Length`); transfer encoding is
not supported. Invalid or duplicate lengths and requests exceeding 1 MiB including
headers receive HTTP 400. Diagnostics exports return success only after the file
has been committed; failed replacements preserve the previous report.

## Diagnostics Source Health

`GET /diagnostics` includes a `source` object for quick capture-source checks:

- `mode`, `source_id`, `has_frame`, `bgra`, `width`, `height`
- `alpha_detected`, `green_background_likely`, `large_source`
- `transparent_ratio`, `translucent_ratio`, `opaque_ratio`, `green_ratio`
- `resize_count`, `sampled_frames`

On macOS, `source.suspended` distinguishes a temporarily blank/suspended window
stream from a closed source. While it is true, the capture session and publishing
connection remain open, but video capture/send counters stop advancing. The last
frame's health fields are historical; `has_frame` does not mean fresh video is
currently arriving. A fresh complete frame clears suspension and resumes video.
A native stream-stop error or confirmed disappearance of the captured native window
stops publishing and requires a new source selection. Some applications retain an
offscreen native window after closing its visible content; that window remains
suspended until restored, destroyed, or explicitly stopped by the user.

Local tools should show these as plain status, for example: transparency detected, green background detected, large source may lower FPS, or sender resized during capture.

`GET /diagnostics` also includes video alpha/encoder fields:

- `ffmpeg_resolved`, `ffmpeg_resolved_path`, `ffmpeg_configured_path`
- `ffmpeg_version`, `ffmpeg_configuration`, `ffmpeg_has_libvpx_vp9`
- On macOS, `ffmpeg_has_libaom_av1` reports software AV1 availability in the probed helper; it does not indicate hardware AV1 support.
- `ffmpeg_is_bundled`, `ffmpeg_is_user_override`, `ffmpeg_gpl_enabled`, `ffmpeg_nonfree_enabled`, `ffmpeg_probe_error`
- `alpha_enabled`, `alpha_background_mode`, `alpha_background_color_rgb`
- `encode_timeouts`, `encode_hard_failures`
- `alpha_packets_sent`, `alpha_encode_failures`, `alpha_encode_timeouts`, `alpha_send_failures`
- `alpha_frames_queued`, `alpha_frames_dropped`

FFmpeg metadata describes the last completed probe for the active configuration.
Diagnostics never launch FFmpeg or wait for a running probe. If no completed
result is available, `ffmpeg_probe_error` says so; capability flags in that
state are unknown rather than evidence that an encoder is missing.

## Video send diagnostics

For VDO.Ninja, `peers[].transport` includes the count of primary video packets resent (`video_retransmissions`). Recent receiver reports supply `video_rtt_ms` and `video_loss_percent` for the latest reported interval. Unavailable measurements are omitted. A receiver can report zero loss after successful repairs.

Compare `video_kbps` (packetized video before pacing), `repair_percent` (requested repairs per 100 video packets) and `congested` across viewers. The window is about one second. `repair_surge` flags heavy repair demand in two consecutive shorter windows. `repairs_limited` counts skipped retransmissions. `fec_negotiated` identifies compatible viewers and `fec_packets` counts parity packets sent.

`pipeline` reports average `capture_to_worker_ms` for fresh frames and `encode_ms` for the main encoder. A positive `live_limit_kbps` caps the configured target. A positive `adaptive_target_kbps` shows the lower target selected during congestion. Zero means no override and -1 means live adjustment is unavailable. Check `peers[].room.assigned_tier` for each viewer's current quality. A positive `pipeline.fallback_target_kbps` shows the target shared by direct viewers on the 360p stream.

If source discovery reports `chunkcast: true`, use `--headless --output=chunkcast` with an exact source. Add `--chunkcast-audio-only` to send only the audio mix. The app prints the viewer link when signed media is ready. Copy `output.watch_url` unchanged from diagnostics, including its fragment. Track `output.viewers`, `output.open_peers`, `output.chunks`, `output.chunk_bytes` and `output.relay_frames` to see how the broadcast is being distributed.

Use `--headless --output=local-test` with a source and `--diagnostics-out=PATH` for a private check. Read `stream_test` for decoded frames, audio activity and delay from the scheduled video slot to local decode. When enough frames arrive, `stream_test.recommendation` suggests local encoder settings. Check upload capacity separately. This mode exits automatically without publishing.

When `video.video_pacing` is on, each peer's `transport.video_pacing` shows the current queue in bytes, packets released, packets scheduled for later delivery, mean and maximum queue delay in milliseconds, largest encoded frame in bytes and failures. Counters reset when the transport is replaced. Queue delay excludes network transit and playback buffering.

`video.send_failures` retains its existing meaning: an attempted video send
returned false, including when its viewer closed during encoding. It includes
both peer sends and external-output failures; it is not a packet-loss count.

`video.peer_send_failure_reasons` breaks down failed primary-video peer sends:

| Reason | Meaning at the send attempt |
| --- | --- |
| `transport_unavailable` | The transport was absent or retired. |
| `empty_packet` | The encoded packet contained no payload. |
| `track_unavailable` | The video track was absent or no longer open. |
| `packetizer_unavailable` | The configured RTP packetizer was absent. |
| `pacer_failed` | The outbound video pacer had failed. |
| `send_failed` | RTP sending failed or raised an unexplained exception. |
| `track_closed_during_send` | The track passed admission, then sending raised libdatachannel's exact `Track is not open` or `Track is closed` error and the track was no longer open. |

These counters add detail without changing send admission or excluding failures
from the aggregate. Transport/track unavailability can occur after a viewer
leaves; it does not by itself prove healthy delivery. Correlate it with receiver
playback, connection state and cleanup. A track closing during a send still
returns false, logs the exception and increments `video.send_failures`. An
unrelated exception remains `send_failed` even if a track closes at the same
time; changed or unknown library error text also remains `send_failed`.
Alpha-track and audio failures keep their
separate existing counters.

Counters reset with the existing capture/live-session counters. Diagnostics read
individual atomics, so totals can briefly differ while sends are in progress;
compare a settled snapshot when reconciling them. An external-output failure
contributes to the aggregate but not the peer breakdown.

## Commands

For temporary bitrate control, start a direct Windows H.264 stream with `--local-control --allow-live-tuning` and a compatible native encoder. Send `{"command":"set_bitrate_limit","kbps":2500}` to `POST /commands`. Use 250 through the configured bitrate, or 0 to remove the limit. The limit applies to all HQ viewers and clears when the encoder is reconfigured or streaming stops. Adaptive bitrate can still lower the target.

Stop capture and streaming without closing the app:

```powershell
Invoke-RestMethod "$($control.base_url)/commands" -Headers $headers -Method Post `
  -ContentType "application/json" -Body '{"command":"stop"}'
```

Stop capture and streaming, then quit the app:

```powershell
Invoke-RestMethod "$($control.base_url)/commands" -Headers $headers -Method Post `
  -ContentType "application/json" -Body '{"command":"quit"}'
```

Export diagnostics:

```powershell
Invoke-RestMethod "$($control.base_url)/commands" -Headers $headers -Method Post `
  -ContentType "application/json" -Body '{"command":"export_diagnostics"}'
```

Create an issue report with current diagnostics and recent log lines:

Automatically named diagnostics exports and issue reports include a timestamp
and UUID so rapid requests retain separate files. Use the returned `path` to
locate each report. An explicit diagnostics export path still replaces that file.

```powershell
Invoke-RestMethod "$($control.base_url)/commands" -Headers $headers -Method Post `
  -ContentType "application/json" -Body '{"command":"issue_report","notes":"Spout sender disappeared after resize"}'
```

Request a transport rebuild for active peers while retaining their logical sessions:

```powershell
Invoke-RestMethod "$($control.base_url)/commands" -Headers $headers -Method Post `
  -ContentType "application/json" -Body '{"command":"refresh_peer_transports"}'
```

This command returns `accepted_peer_count`. Recovery is asynchronous; inspect subsequent diagnostics and receiver playback. HTTP 409 means no active peers were accepted for refresh.

## Local LLM Usage

A local agent should:

1. Launch the compiled app with `--local-control` or check for the discovery file.
2. Read `control.json`.
3. Call `/schema` to learn the supported contract.
4. Call `/diagnostics`, `/logs/recent`, and source endpoints before deciding what to do.
5. Use `issue_report` when asking a user or developer for help, because it captures app state and recent logs in one file.
6. Use `stop` or `quit` only when the user explicitly asks or the workflow clearly owns the app process.

This HTTP API intentionally does not start or reconfigure a live stream. The optional [MCP bridge](ai-control.md) supplies structured launch settings through the existing command-line startup workflow, plus status, monitoring, source discovery, reports, and lifecycle controls. To change launch settings, quit the bridge-owned instance and launch again.

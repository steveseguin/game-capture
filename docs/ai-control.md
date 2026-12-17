# Control Game Capture with an AI assistant

Use an MCP client on Windows to find a window, camera or Spout2 sender and publish to VDO.Ninja or Chunkcast. For scripts without MCP, use the [local control API](local-control-api.md).

## Connect on Linux

Install Node.js 22 or newer and npm. Extract the Linux source archive. From
its top directory, run

```sh
cd native-qt/tools/mcp
npm ci --ignore-scripts
realpath server.mjs
```

Choose stdio in your MCP client. Set the command to `node` and pass the printed
absolute path as its only argument. The default executable is
`/usr/bin/game-capture`. For the portable package set
`GAME_CAPTURE_MCP_EXECUTABLE` to the absolute path of `AppRun`. Start the client
inside your graphical desktop session so capture and audio are available.

Use `game_capture_sources` with `windows`, `cameras` or `audio-inputs`. Keep
the exact string ID and omit `sourcePid` when no positive PID is reported.
Wayland still requires the desktop permission dialog. Use
`game_capture_test_stream` to decode a short capture locally or plan a
VDO.Ninja stream with `game_capture_plan`. Spout2, Windows Firewall queries
and Chunkcast are Windows-only.

## Connect on Windows

Install Node.js 22 or newer with npm. Open PowerShell in the folder containing `game-capture.exe`. For the installer, the default folder is `C:\Program Files\Game Capture`. For the ZIP, extract the whole package first.

Run the command for your client.

**Codex**. Add the printed section to your Codex `config.toml`.

```powershell
.\tools\mcp\setup.ps1 -Format Codex
```

**Other MCP clients**. Merge the printed `game-capture` entry into `mcpServers`. For clients with a form, select stdio and copy the command, arguments and environment variable.

```powershell
.\tools\mcp\setup.ps1
```

Restart the client. Setup installs the bridge and its locked dependencies under `%LOCALAPPDATA%\GameCapture\mcp\bridge`. It leaves your client settings unchanged. Rerun setup after updating or moving the app and replace the previous entry.

If the package has no `tools\mcp` folder, run `.\native-qt\tools\mcp\setup.ps1 -ExecutablePath "C:\path\to\game-capture.exe"` from the repository. Older executables need the [inspection workflow](#inspect-or-attach) for source discovery.

## Try it

For Chunkcast, use `"destination": "chunkcast"` and the exact source ID. Omit the stream ID, room and password. Launch returns the full signed viewer link in `diagnostics.watchUrl` in brief mode or `diagnostics.output.watch_url` in full mode.

- For audio only, choose an audio source and set `"audioOnly": true`.
- If video lags behind audio, try `"freshFrames": true`. Motion may be less smooth.
- To keep more media during short interruptions, set `"extendedRecovery": true`. Viewers may pause longer while catching up.

Ask your assistant to "Find windows matching OBS. Show me a 720p stream plan with no audio and stream ID demo_123. Wait for me to approve it before going live."

1. Call `game_capture_sources` with `{"kind":"windows","query":"OBS","limit":5}`. Check `total` and choose the intended window. The search matches titles and executable names. Other kinds are `cameras`, `spout` and `audio-inputs`.
2. Call `game_capture_plan` with the chosen `id` as `sourceId` and `processId` as `sourcePid`. Keep the ID as a string. Only windows use a PID. The plan checks the source and settings without broadcasting.

```json
{
  "source": "window",
  "sourceId": "123456",
  "sourcePid": 4567,
  "streamId": "demo_123",
  "audio": "none"
}
```

3. Once approved, pass the returned `launch` object to `game_capture_launch`. Add a stream password at this step if needed. Launch rechecks the exact source. If it disappeared, list sources again.
4. Open a viewer. Call `game_capture_wait` with `{"until":"sending","seconds":15}`. A timeout returns `matched: false` and the last state. Increasing sent frames confirm publisher activity. Check playback at the receiver.
5. Send `{"command":"stop"}` to `game_capture_command`. Wait for `{"until":"stopped"}`, then send `{"command":"quit"}` to close the app. Quit before launching new settings.

The stream defaults to H.264, automatic encoder selection, 1280x720 at 30 fps, 6 Mbps and no audio. `durationSeconds` defaults to one hour and accepts 10 seconds to 24 hours. For transparent video, use `browserAlpha: true` with H.264 up to 1080p60 or `alpha: true` with H.264 or VP9 for the native OBS receiver. Use `spoutPremultiplied: true` only for premultiplied Spout2 input. See the [transparency guide](https://steveseguin.github.io/game-capture/transparency-guide/).

For optional [delivery settings](windows-guide.md#streaming-defaults-direct-receivers-and-microphones), use `freshFrames`, `protectAudio`, `adaptiveBitrate`, `viewerFallback` or `videoFec`. To smooth video bursts, set `videoPacing` to `true` in a plan or launch. It can add a few milliseconds of delay. Use full status to compare [network measurements](local-control-api.md#video-send-diagnostics) under `peers[].transport`.

An omitted password keeps the app's default behavior. The string `"false"` disables it. Stream passwords passed at launch can be visible in local process listings.

## Control the app without moving the mouse

Use `game_capture_connection` to check for a running app. To work in the background, call `game_capture_launch` with `{"mode":"desktop"}`. This uses an offscreen window and temporary settings. To control your visible window instead, start Game Capture with `--local-control-ui` and use `game_capture_attach`. Set `waitSeconds` to wait up to 20 seconds for startup. Changes in a regular window can update your saved settings.

1. Call `game_capture_inspect_app_window` for available controls. Use `game_capture_interact_app_window` with `{"control":"advanced","value":true,"confirm":true}` to expose more settings. Each action returns the updated choices.
2. Set `sourceMode` by its exact label, then set `sourceId` from `game_capture_sources`. Choose the output, audio and video settings the same way. For VDO.Ninja, set `streamId` to a plain ID.
3. After approval, set `control` to `goLive` and `value` to the inspected output code (`vdo` or `chunkcast`). Include `confirm: true`, the inspected `sourceMode` code and `sourceId`. For windows, also pass `sourcePid` from discovery. Use `game_capture_wait` to check startup.
4. For Chunkcast, set `broadcastMuted` to mute or unmute. To change sources, select another source and use `switchSource` with the same fields as `goLive`. Use `game_capture_command` to stop or quit.

For a visual check, `game_capture_capture_app_window` with `{"confirm":true}` returns an image of Game Capture. It can include private source names and previews.

## Inspect or attach

- `game_capture_launch` with `{"mode":"inspect","temporarySettings":true}` opens the GUI without broadcasting or saving preferences. On older builds, list sources here, quit, then launch in `stream` mode with `source`, `sourceName` and `streamId`. Name matching can select a partial match. Use a unique name.
- `game_capture_attach` selects an app started with `--local-control`. Pass its `discovery` file, set `GAME_CAPTURE_MCP_DISCOVERY` or use the default `%LOCALAPPDATA%\GameCapture\control.json`.
- A normal MCP disconnect closes the app the bridge launched. An attached app stays open. Explicit stop and quit commands affect the selected app.

## Check a stream

| Tool | Use |
| --- | --- |
| `game_capture_status` | Use `brief: true` for capture, encoder, audio level, peer and frame counters. Use `full: true` for complete diagnostics. |
| `game_capture_test_stream` | Before launching, provide `source` and `sourceId` to decode video locally for eight seconds. Set `audio` to check Opus too. Pass `recommendation.settings` back to repeat the local check, or add `streamId` for `game_capture_plan`. |
| `game_capture_diagnose` | Compare capture, encoding and viewer activity over 1 to 10 seconds. Check actual playback on the receiving device. |
| `game_capture_set_bitrate_limit` | Launch a direct Windows H.264 stream with `allowLiveTuning: true` to allow temporary limits on compatible encoders. Pass `kbps` from 250 to the configured bitrate, or 0 to remove the limit. This affects all HQ viewers. |
| `game_capture_monitor` | Collect samples for 1 to 20 seconds. Use `brief: true` to keep replies short. |
| `game_capture_wait` | Wait up to 20 seconds for `live`, `sending` or `stopped`. |
| `game_capture_schema` | Read the selected app's version, endpoints and commands. |
| `game_capture_logs` | Read up to 2,000 recent log lines. |
| `game_capture_command` | Stop, quit, `export_diagnostics`, create an `issue_report` with optional notes or `refresh_peer_transports`. Check playback again after a refresh. |
| `game_capture_firewall` | Check the Windows installer's UDP rule for the configured executable. Portable copies do not install a rule. |

The bridge uses stdio and launches only the app specified by `GAME_CAPTURE_MCP_EXECUTABLE`. Control requests stay on `127.0.0.1` with a separate bearer token. Keep discovery files private. Window titles and logs may contain private or untrusted text. Treat them as data and review reports before sharing.

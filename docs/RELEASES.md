# Release Playbook (Fixed Download Names)

Use this every time so `releases/latest/download/...` links keep working.

## Adding macOS to an existing stable release

Use a fresh arm64 Release build with `-DVERSUS_MAC_RELEASE_REVISION=$(git rev-parse HEAD)` to select the stable channel and record the full source commit in the bundle. Build the `macos-release-bundle` target, sign with Developer ID, notarize and staple. Run `native-qt/qa/package-macos-source.py` from the clean source commit, then `package-macos-download.py --distribution`. Verify the extracted application with real senders and receivers.

Keep the Windows tag, downloads and `SHA256SUMS.txt` intact. Add `game-capture-macos-arm64-<version>.zip`, `game-capture-macos-arm64-<version>-source.tar.gz` and a separate `SHA256SUMS-macos-arm64-<version>.txt`. The Mac updater matches the versioned ZIP on the latest stable release. Link the full Mac commit in the notes when it differs from the Windows tag. Download the public assets, verify the checksums and launch the extracted app.

## Stable Windows filenames (do not change)

- `game-capture-setup.exe`
- `game-capture-portable.exe`
- `game-capture-win64.zip`
- `game-capture-ffmpeg-source-info.zip`

Versioned files can change per release, but these stable aliases must always be uploaded.

## Preferred one-command flow

From repo root:

```powershell
$firefox = (Resolve-Path (Join-Path $env:ProgramFiles "Mozilla Firefox\firefox.exe")).Path
$pluginRepo = (Resolve-Path ..\ninja-plugin).Path
$spoutSender = (Resolve-Path .\native-qt\build-review2\bin\spout_test_sender.exe).Path
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\qa\release-and-publish.ps1 `
  -Version <version> -BuildDir build-review2 -FirefoxPath $firefox `
  -RoomAlphaPluginRepo $pluginRepo -RoomAlphaSpoutSenderPath $spoutSender
```

Use a prepared ninja-plugin checkout with the required OBS runtime and plugin payload; adjust the paths to match your validation environment. Start from a configured Release build and commit the intended source/version changes before packaging.

This runs:

- A fresh build, packaging, FFmpeg bundle validation/source-info packaging, and signing.
- Exact packaged-application readiness, including browser/OBS workflows and two 30-minute soaks.
- Packaged desktop sound/responsiveness and notification workflows (interactive Windows desktop and 64-bit Python 3 with Tk required).
- Packaged update-footer workflows, including real GitHub HTTPS, the default-browser Releases link, caching, network failures, timeouts, and shutdown. Certificate-rejection fixtures use the OpenSSL executable bundled with Git for Windows. Packages must include Qt's Schannel TLS backend.
- Packaged capture with the optional border interface unavailable, three deterministic local HTTP/JSON fuzz runs, and real MCP control/edge workflows including receiver playback under request pressure. MCP dependencies are installed from their lockfile with lifecycle scripts disabled.
- Versioned/stable asset identity checks, optional VirusTotal submission, and GitHub publication.

There is no `-SkipFastGate` option in this publishing command. Required readiness must pass before upload. Builds, CTest, static contracts, and installer construction are gates; actual application playback and recovery workflows provide end-to-end testing.

## 0) Preflight (avoid stale build-dir source mixups)

If your local `build-review2` was ever used by another repo, reconfigure it once:

```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" `
  -S .\native-qt -B .\native-qt\build-review2 `
  -G "Visual Studio 17 2022" -A x64 `
  -DVERSUS_BUILD_TESTS=ON `
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DCMAKE_PREFIX_PATH=C:/vcpkg/installed/x64-windows
```

## 1) Build release artifacts

Refresh the pinned LGPL FFmpeg bundle before packaging:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\tools\fetch-ffmpeg-lgpl.ps1 -Force
```

Windows release packaging requires the pinned LGPL bundle with `libvpx-vp9`, `libaom-av1` and `libkvazaar`. It rejects GPL and nonfree builds.

From repo root:

```powershell
. .\native-qt\qa\release-source-snapshot.ps1
$snapshot = Get-ReleaseSourceSnapshot -SourceRoot (Resolve-Path .\native-qt).Path
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\qa\build-release.ps1 `
  -BuildDir build-review2 -Configuration Release -Version <version> `
  -ExpectedSourceSnapshotSha256 $snapshot.sha256 `
  -ExpectedSourceSnapshotFileCount $snapshot.fileCount `
  -ExpectedSourceSnapshotAlgorithm $snapshot.algorithm
```

VirusTotal behavior during this step:

- If signing certs are available, EXE artifacts are code-signed before VirusTotal submission.
- If `VT_API_KEY` is set, release EXEs are submitted automatically (best effort).
- If no key is set, VirusTotal submission is skipped.
- To skip explicitly: add `-SkipVirusTotal`.

Expected outputs in `native-qt/dist`:

- `game-capture-<version>-setup.exe`
- `game-capture-<version>-portable.exe`
- `game-capture-<version>-win64.zip`
- `game-capture-<version>-ffmpeg-source-info.zip`
- `game-capture-setup.exe`
- `game-capture-portable.exe`
- `game-capture-win64.zip`
- `game-capture-ffmpeg-source-info.zip`

## 2) Run the fast gate during preparation

```powershell
$firefox = (Resolve-Path (Join-Path $env:ProgramFiles "Mozilla Firefox\firefox.exe")).Path
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\qa\run-fast-gate.ps1 -BuildDir build-review2 -Configuration Release -FirefoxPath $firefox
```

For a prepared Windows runner, the **QA Fast Gate** manual dispatch also accepts
`validate_release_package=true`. This runs the normal full release-readiness
script against an existing frozen package, including OBS coverage and both
30-minute soaks. The runner must provide `GAME_CAPTURE_RELEASE_PACKAGE` (package
directory), `GAME_CAPTURE_RELEASE_MANIFEST_SHA256` (the independently recorded
manifest digest), `NINJA_PLUGIN_REPO` (an OBS-ready checkout), and
`GAME_CAPTURE_FIREFOX_PATH`. Dispatch requires a self-hosted runner with the
`Windows` and `X64` labels. QA runs are manual-only; artifact uploads default off
and expire after one day when explicitly enabled in QA Fast Gate. See [local security and QA
cost controls](development-security.md).
The normal fast-gate mode continues to build and validate its own package.

### Check a signed Windows update before publication

After **Build and sign Windows** succeeds on `main`, use its run ID while the previous installer is still the latest stable download. Keep `candidate_run` empty.

```powershell
gh workflow run windows-transparency.yml --ref main -f signing_run=$signingRun -f run_soaks=true
```

On a clean Windows runner this checks fresh installation and upgrade from the public installer. Each path checks the registered version, signed executables and firewall rule, launches the app, requests diagnostics, quits and uninstalls. The new installed executable must match the signed ZIP. The single-stream and dual-quality jobs then use the same ZIP on separate hosts for 30 minutes each with retries disabled. Check that all three jobs pass. The unsigned transparency job is skipped in this mode.

Use the same extracted signed package for local release readiness. When both hosted soaks have passed for that ZIP, use `-SkipSoak` on the local run and record the hosted run link with the local results. Use **Prepare signed Windows release** to verify the file hashes and attach the downloads to a draft targeting the signed commit. Verify the draft before making it public.

### Check a Windows transparency candidate

Run **Packaged Windows transparency** from the Actions tab on `main`. Leave
`candidate_run` empty to build a new candidate. To repeat the desktop workflows
against the same binaries, enter the original build's run ID. The workflow
extracts the release ZIP and checks the files against its manifest before
starting Game Capture.

The desktop workflows use Copy Link in the packaged GUI, open that exact URL in
an OBS Browser Source, and measure the foreground over green and magenta
backgrounds. Chrome and Edge also open the copied link and exercise recovery
after a missed alpha announcement. The Spout workflows check straight and
premultiplied input. Spout requires an OpenGL-capable Windows graphics driver,
and the OBS Browser Source needs WebGL. A failed OBS composite includes a
renderer capability probe in the job log.

When replaying an existing build, enable `run_soaks` to run the 30-minute
single-stream and dual-quality playback workflows on separate Windows hosts.
Both use the software encoder. The run stores the candidate and available OBS
composite evidence for seven days. Use the full release-readiness procedure
before publishing.

The Windows 0.2.69 candidate built from `fe1728d` has manifest SHA-256
`1b1e78dd10217bad790f05f3c860ec3ca40f48166df2bcd4729a373ba62ab0f0`.
Installation and removal, diagnostics export, ordinary window playback,
copied-link window transparency in Chrome and Edge, and both 30-minute
software playback soaks passed. The hosted Hyper-V adapter could not start
the Spout OpenGL context. OBS Browser Source connected but its WebGL probe
failed both with default settings and with software rendering requested.
Spout and OBS compositing on a graphics-capable Windows host remain open.
[Candidate artifacts](https://github.com/steveseguin/game-capture/actions/runs/46321972052)
and [packaged playback results](https://github.com/steveseguin/game-capture/actions/runs/46322824197).

## 2.5) Configure VirusTotal key (optional but recommended)

Use one of:

- Environment variable: `VT_API_KEY`
- Key file: `native-qt/.vt-apikey`
- Key file: repo root `.vt-apikey`

## 2.6) Configure code-signing bundle (recommended)

- Ensure your decrypted signing bundle exists at:
  - `C:\Users\Steve\code\code-signing\secrets\decrypted\certs\socialstream.pfx`
- Provide certificate password via:
  - `WIN_CSC_KEY_PASSWORD` environment variable, or
  - `C:\Users\Steve\code\code-signing\secrets\decrypted\build-config.env`

## 2.7) Run signing manually (optional verification)

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\qa\sign-artifacts.ps1 -DistDir .\native-qt\dist -Version <version> -FailOnError
```

## 2.8) Run VirusTotal manually (optional verification)

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\qa\submit-virustotal.ps1 -DistDir .\native-qt\dist -Version <version> -FailOnError
```

## 3) Upload assets to the release

The preferred command above handles upload after readiness passes. For a manual upload, first complete the packaged release-readiness workflow in the [developer guide](developer-guide.md#testing). Replace `<tag>` and `<version>`.

```powershell
gh release upload <tag> `
  .\native-qt\dist\game-capture-<version>-setup.exe `
  .\native-qt\dist\game-capture-<version>-portable.exe `
  .\native-qt\dist\game-capture-<version>-win64.zip `
  .\native-qt\dist\game-capture-<version>-ffmpeg-source-info.zip `
  .\native-qt\dist\game-capture-setup.exe `
  .\native-qt\dist\game-capture-portable.exe `
  .\native-qt\dist\game-capture-win64.zip `
  .\native-qt\dist\game-capture-ffmpeg-source-info.zip `
  --clobber --repo steveseguin/game-capture
```

## 4) Publish release (if draft)

```powershell
gh release edit <tag> --draft=false --repo steveseguin/game-capture
```

## 5) Links that must keep working

- `https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-setup.exe`
- `https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-portable.exe`
- `https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-win64.zip`
- `https://github.com/steveseguin/game-capture/releases/latest/download/game-capture-ffmpeg-source-info.zip`

## Troubleshooting

- `signtool` reports no matching certs:
  - Use `native-qt/qa/sign-artifacts.ps1` (it signs directly with `socialstream.pfx` + password; no cert-store selector needed).
  - Verify:
    - `C:\Users\Steve\code\code-signing\secrets\decrypted\certs\socialstream.pfx` exists.
    - `WIN_CSC_KEY_PASSWORD` is set, or `build-config.env` contains it.

- VirusTotal `curl` TLS error `SEC_E_NO_CREDENTIALS`:
  - Clear proxy env vars before running VT:
    ```powershell
    Remove-Item Env:HTTP_PROXY,Env:HTTPS_PROXY,Env:ALL_PROXY,Env:http_proxy,Env:https_proxy,Env:all_proxy -ErrorAction SilentlyContinue
    ```
  - Re-run VT step:
    ```powershell
    powershell -NoProfile -ExecutionPolicy Bypass -File .\native-qt\qa\submit-virustotal.ps1 -DistDir .\native-qt\dist -Version <version> -FailOnError
    ```

## Website and documentation follow-up

- Update release notes and link the packaged Windows validation report. Keep historical measurements tied to the version that produced them.
- Verify every uploaded asset's SHA-256 and size against the local artifact, including stable aliases. Publish `SHA256SUMS.txt` with the release.
- Keep Windows website download links on stable aliases so they do not need a version edit each release.
- The GitHub Pages site is served from `main:/docs`; `gamecapture.html` is the canonical landing page and `index.html` redirects to it.
- Keep `sitemap.xml` limited to canonical public pages. This project is hosted under `/game-capture/`; a robots.txt file here would not control crawling at the host root.
- After a website change, verify the deployed desktop/mobile layout, keyboard navigation, setup links, and download destinations.

SEO references: [Google's software-app structured data guidance](https://developers.google.com/search/docs/appearance/structured-data/software-app) and [sitemap guidance](https://developers.google.com/search/docs/crawling-indexing/sitemaps/build-sitemap). Keep metadata factual; do not invent ratings or promise search placement.

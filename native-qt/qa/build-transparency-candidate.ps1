# Build the Windows candidate on a fresh hosted runner using the release packager.
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/..").Path
$build = Join-Path $root 'build-transparency'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC x64 tools unavailable' }
$devcmd = Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
foreach ($line in (& cmd.exe /d /s /c "`"$devcmd`" -arch=amd64 -host_arch=amd64 >nul && set")) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path ('Env:' + $Matches[1]) -Value $Matches[2] }
}
$qtParent = Join-Path $env:RUNNER_TEMP 'capture-qt'
py -3.12 -m pip install --disable-pip-version-check 'aqtinstall==3.3.0'
py -3.12 -m aqt install-qt windows desktop 6.9.3 win64_msvc2022_64 --outputdir $qtParent --archives qtbase
$qt = Join-Path $qtParent '6.9.3/msvc2022_64'
$env:PATH = "$qt/bin;$env:PATH"
$env:QT_PLUGIN_PATH = "$qt/plugins"
. "$root/qa/release-source-snapshot.ps1"
$snapshot = Get-ReleaseSourceSnapshot -SourceRoot $root
if (!$snapshot) { throw 'Could not snapshot candidate source' }
cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" -DVERSUS_BUILD_TESTS=ON
cmake --build $build --config Release --target game-capture spout_test_sender test_packed_alpha --parallel 4
ctest --test-dir $build -R '^PackedAlphaGate$' --no-tests=error --output-on-failure
& "$root/tools/fetch-ffmpeg-lgpl.ps1"
$version = [regex]::Match((Get-Content "$root/CMakeLists.txt" -Raw), 'project\(game-capture-native-qt VERSION ([\d.]+)').Groups[1].Value
& "$root/qa/build-release.ps1" -BuildDir build-transparency -Version $version -Configuration Release `
    -ExpectedSourceSnapshotSha256 $snapshot.sha256 -ExpectedSourceSnapshotFileCount $snapshot.fileCount `
    -ExpectedSourceSnapshotAlgorithm $snapshot.algorithm -RuntimeDependencyMode Imported -RequireReleaseArtifacts -SkipVirusTotal
$extracted = Join-Path $env:RUNNER_TEMP 'capture-package'
Expand-Archive -LiteralPath "$root/dist/game-capture-$version-win64.zip" -DestinationPath $extracted
$manifest = Get-Content "$extracted/release-artifact-manifest.json" -Raw | ConvertFrom-Json
foreach ($item in $manifest.payload.files) {
    if ((Get-FileHash -LiteralPath (Join-Path $extracted $item.relativePath)).Hash -ne $item.sha256) {
        throw "Extracted file differs from release manifest: $($item.relativePath)"
    }
}
Add-Content $env:GITHUB_ENV "CAPTURE_SENDER=$build/bin/spout_test_sender.exe"
Add-Content $env:GITHUB_ENV 'CAPTURE_PACKAGE_READY=1'

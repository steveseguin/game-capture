# Use a disposable OBS profile so the GUI workflow never changes the operator's scene.
param([Parameter(Mandatory)][string]$Root)
$ErrorActionPreference = 'Stop'
if (Test-Path $Root) { throw "Choose a fresh portable OBS directory: $Root" }
$archive = Join-Path $env:RUNNER_TEMP 'obs-alpha-32.2.2.zip'
Invoke-WebRequest 'https://github.com/obsproject/obs-studio/releases/download/32.2.2/OBS-Studio-32.2.2-Windows-x64.zip' -OutFile $archive
if ((Get-FileHash $archive).Hash -ne '4d6e40e3ab155f56b30de517380566a206d74b63cdf5ad49aa596924768f97e1') {
    throw 'OBS archive digest mismatch'
}
Expand-Archive $archive $Root
$config = Join-Path $Root 'config/obs-studio'
$profile = Join-Path $config 'basic/profiles/Transparency'
$socket = Join-Path $config 'plugin_config/obs-websocket'
New-Item -ItemType Directory -Force $profile, $socket | Out-Null
Set-Content -LiteralPath "$profile/basic.ini" -Value "[General]`nName=Transparency" -Encoding utf8NoBOM
Set-Content -LiteralPath "$socket/config.json" -Value '{}' -Encoding utf8NoBOM

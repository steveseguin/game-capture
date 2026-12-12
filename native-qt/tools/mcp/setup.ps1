param(
    [string]$ExecutablePath = '',
    [ValidateSet('Json', 'Codex')][string]$Format = 'Json'
)
$ErrorActionPreference = 'Stop'

if (!$ExecutablePath) {
    $ExecutablePath = Join-Path $PSScriptRoot '..\..\game-capture.exe'
    if (!(Test-Path -LiteralPath $ExecutablePath -PathType Leaf)) {
        $programs = if ($env:ProgramW6432) { $env:ProgramW6432 } else { $env:ProgramFiles }
        $ExecutablePath = Join-Path $programs 'Game Capture\game-capture.exe'
    }
}
$app = Get-Item -LiteralPath $ExecutablePath -ErrorAction SilentlyContinue
if (!$app -or $app.PSIsContainer -or !(Test-Path -LiteralPath (Join-Path $app.DirectoryName 'platforms\qwindows.dll') -PathType Leaf)) {
    throw 'Use -ExecutablePath with game-capture.exe in the installed app or an extracted Windows ZIP.'
}
$exe = $app.FullName
$node = (Get-Command node.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
$npm = (Get-Command npm.cmd -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (!$node -or !$npm -or [int](& $node -p 'parseInt(process.versions.node)') -lt 22) {
    throw 'Install Node.js 22 or newer with npm and run setup again.'
}

# Keep dependencies in the user's profile so the installed app can stay read-only.
$root = Join-Path $env:LOCALAPPDATA 'GameCapture\mcp\bridge'
$bridge = Join-Path $root 'mcp'
New-Item -ItemType Directory -Path $bridge -Force | Out-Null
foreach ($file in 'server.mjs', 'package.json', 'package-lock.json') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $bridge -Force
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\check-firewall.ps1') -Destination $root -Force
$lock = (Get-FileHash -LiteralPath (Join-Path $bridge 'package-lock.json')).Hash
$stamp = Join-Path $bridge 'node_modules\.game-capture-lock'
if (!(Test-Path -LiteralPath $stamp) -or (Get-Content -LiteralPath $stamp) -ne $lock) {
    & $npm ci --prefix $bridge --ignore-scripts --no-audit --no-fund --no-update-notifier --loglevel=error | Out-Null
    if ($LASTEXITCODE) { throw 'Could not install the locked MCP dependencies. Check npm access and rerun setup.' }
    Set-Content -LiteralPath $stamp -Value $lock -Encoding Ascii
}

$server = Join-Path $bridge 'server.mjs'
if ($Format -eq 'Codex') {
    @"
[mcp_servers.game-capture]
command = $(ConvertTo-Json $node)
args = [$(ConvertTo-Json $server)]
env = { GAME_CAPTURE_MCP_EXECUTABLE = $(ConvertTo-Json $exe) }
"@
    return
}

@{ mcpServers = @{ 'game-capture' = @{
    command = $node
    args = @($server)
    env = @{ GAME_CAPTURE_MCP_EXECUTABLE = $exe }
} } } | ConvertTo-Json -Depth 5

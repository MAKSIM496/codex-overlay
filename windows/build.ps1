param([string]$Zig = 'zig')
$ErrorActionPreference = 'Stop'
& $Zig cc -Os -s '-Wl,--subsystem,windows' "$PSScriptRoot/meter.c" -o "$PSScriptRoot/CodexOverlay.exe" -luser32 -lgdi32 -lole32 -loleaut32 -luuid -lshell32
if ($LASTEXITCODE) { throw 'Zig build failed' }

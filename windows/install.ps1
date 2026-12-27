param([string]$Zig = 'zig')
$ErrorActionPreference = 'Stop'
$service = New-Object -ComObject Schedule.Service
$service.Connect()
$folder = $service.GetFolder('\')
$name = 'CodexOverlay-OnLaunch'
$dest = Join-Path $env:LOCALAPPDATA 'CodexOverlay'
$exe = Join-Path $dest 'CodexOverlay.exe'
if (!(Get-AppxPackage -Name OpenAI.Codex)) { throw 'Install the Codex Store app first.' }
if ((Test-Path $exe) -or ($folder.GetTasks(1) | Where-Object Name -eq $name)) {
    throw 'Existing Codex Overlay installation detected. No changes made.'
}
& "$PSScriptRoot/build.ps1" -Zig $Zig
New-Item -ItemType Directory -Force -Path $dest | Out-Null
Copy-Item "$PSScriptRoot/CodexOverlay.exe" $exe
$def = $service.NewTask(0)
$def.Principal.UserId = [Security.Principal.WindowsIdentity]::GetCurrent().Name
$def.Principal.LogonType = 3
$def.Settings.DisallowStartIfOnBatteries = $false
$def.Settings.StopIfGoingOnBatteries = $false
$def.Settings.ExecutionTimeLimit = 'PT0S'
$def.Settings.MultipleInstances = 2
$trigger = $def.Triggers.Create(0)
$trigger.Subscription = @"
<QueryList><Query Id='0' Path='Microsoft-Windows-AppModel-Runtime/Admin'><Select Path='Microsoft-Windows-AppModel-Runtime/Admin'>*[System[EventID=201] and EventData[Data[@Name='ApplicationName']='OpenAI.Codex_2p2nqsd0c76g0!App' and Data[@Name='ImageName']='ChatGPT.exe']]</Select></Query></QueryList>
"@
$action = $def.Actions.Create(0)
$action.Path = $exe
try {
    $task = $folder.RegisterTaskDefinition($name, $def, 2, $def.Principal.UserId, $null, 3)
} catch {
    Remove-Item -LiteralPath $exe
    throw
}
if (Get-Process -Name ChatGPT -ErrorAction SilentlyContinue) { $null = $task.Run($null) }
Write-Output "Installed $exe ($name)"

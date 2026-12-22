#Requires -Version 7.0
<#
.SYNOPSIS
Checks planned handoff, an abrupt crash, or a single guest losing only incoming traffic.
Only a planned handoff may create a replacement listen server.
.EXAMPLE
pwsh -File Scripts/Tests/Test-HostMigration.ps1 -EnginePath W:/Games/UE_5.5
#>
[CmdletBinding()]
param(
    [string] $EnginePath,
    [ValidateRange(1024,65533)][int] $Port = 19171,
    [switch] $Lobby,
    [ValidateSet('Planned', 'Crash', 'Partition')][string] $Scenario = 'Planned'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$project = Join-Path $root 'ProjectSneak.uproject'
if (!$EnginePath) {
    $version = (Get-Content -Raw $project | ConvertFrom-Json).EngineAssociation
    $EnginePath = (Get-ItemProperty "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$version").InstalledDirectory
}
$exe = Join-Path $EnginePath 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
$run = (New-Item -Type Directory -Path "$root/Saved/MultiplayerSmoke/Migration-$(Get-Date -Format yyyyMMdd-HHmmss)-$PID" -Force).FullName
$cache = (New-Item -Type Directory -Force -Path "$root/Saved/MultiplayerSmoke/DerivedDataCache").FullName
$instances = @{}
$map = if ($Lobby) { 'Lvl_TutoHub' } else { 'Lvl_DungeonFloor_Master' }
$result = [ordered]@{ passed = $false; map = $map; port = $Port; scenario = $Scenario }
# Trigger the real in-game quit or packet simulation only after the backup is armed.
$trigger = (Join-Path $run 'Trigger.py').Replace('\','/')
@'
from pathlib import Path
import unreal as u

def trigger(delta):
    flag = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())).parents[1] / 'trigger'
    if not flag.exists():
        return
    for pc in u.ObjectIterator(u.PlayerController):
        if isinstance(pc.get_outer(), u.Level) and pc.is_local_controller() and pc.player_state:
            u.unregister_slate_post_tick_callback(handle)
            if flag.read_text().strip() == 'Partition':
                u.SystemLibrary.execute_console_command(pc, 'Net PktIncomingLoss=100', pc)
            else:
                u.SystemLibrary.quit_game(pc, pc, u.QuitPreference.QUIT, False)
            break

handle = u.register_slate_post_tick_callback(trigger)
'@ | Set-Content -LiteralPath $trigger
function Start-Game($role, $url, $bind) {
    $profile = (New-Item -Type Directory -Path "$run/$role/Shaders").Parent.FullName
    $arguments = @(
        "`"$project`"", $url, '-game', '-NoSteam', '-NoSound', '-NullRHI', '-RenderOffScreen',
        '-unattended', '-NoCrashDialog', '-NoSplash', '-NoSourceControl', '-NoLiveCoding',
        '-DDC=NoZenLocalFallback', '-SharedDataCachePath=None', "-LocalDataCachePath=`"$cache`"",
        '-NoTraceServer', '-NoShaderCompile', '-MULTIHOME=127.0.0.1', "-Port=$bind", '-PktLag=80',
        '-LogCmds="LogHostMigration Verbose"',
        "-UserDir=`"$profile`"", "-ShaderWorkingDir=`"$profile/Shaders`"", "-AbsLog=`"$run/$role.log`""
    )
    if (($Scenario -eq 'Planned' -and $role -eq 'Host') -or ($Scenario -eq 'Partition' -and $role -eq 'Backup')) {
        $arguments += @('-EnablePlugins=PythonScriptPlugin', '-ExecCmds="t.MaxFPS 30,CsvProfile Frames=75"',
            "-csvExecCmds=`"55:py exec(open(r'$trigger').read())`"", '-csvAllCategoriesDisabled')
    } else {
        $arguments += '-ExecCmds="t.MaxFPS 30"'
    }
    $instances[$role] = Start-Process -FilePath $exe -WorkingDirectory $root -WindowStyle Hidden -ArgumentList $arguments -PassThru
}
function Wait-EventLog($role, $pattern, $timeout = 100) {
    $deadline = [datetime]::UtcNow.AddSeconds($timeout)
    do {
        if ($instances[$role].HasExited) { throw "$role exited early. See $run/$role.log" }
        if ((Test-Path "$run/$role.log") -and (Select-String -Path "$run/$role.log" -Pattern $pattern -Quiet)) { return }
        Start-Sleep -Milliseconds 300
    } while ([datetime]::UtcNow -lt $deadline)
    throw "Timed out waiting for $role to log '$pattern'. See $run"
}
try {
    Start-Game Host "/Game/ProjectSneak/Levels/${map}?listen" $Port
    Wait-EventLog Host "IpNetDriver listening on port $Port\b"
    Start-Game Backup "127.0.0.1:$Port" ($Port+1)
    Wait-EventLog Backup 'LogNet: Welcomed by server'
    if ($Scenario -ne 'Partition') {
        Start-Game Guest "127.0.0.1:$Port" ($Port+2)
        Wait-EventLog Guest 'Migration backup 0'
    }
    Wait-EventLog Backup 'Migration backup 1'
    Start-Sleep -Seconds 5
    $timer = [Diagnostics.Stopwatch]::StartNew()
    if ($Scenario -eq 'Crash') {
        $instances.Host.Kill()
    } else {
        $Scenario | Set-Content -LiteralPath "$run/trigger"
    }
    if ($Scenario -eq 'Planned') {
        Wait-EventLog Backup 'Replacement host ready' 125
        Wait-EventLog Guest 'Rejoined replacement host' 45
        Wait-EventLog Backup 'LogNet: Join succeeded:' 10
    } else {
        Wait-EventLog Backup 'No confirmed host shutdown. Skipping takeover.' 75
        if ($Scenario -eq 'Crash') {
            Wait-EventLog Guest 'No confirmed host shutdown. Skipping takeover.' 45
        } else {
            Wait-EventLog Backup 'PktIncomingLoss set to 100' 5
            if ($instances.Host.HasExited) { throw 'The original host exited during the partition test.' }
        }
        Start-Sleep -Seconds 5
    }
    $result.seconds = [math]::Round($timer.Elapsed.TotalSeconds, 2)
    foreach ($role in $instances.Keys) {
        $log = Get-Content -Raw "$run/$role.log"
        if ($log -match 'Fatal error:|Unhandled Exception:|Ensure condition failed:|Blueprint Runtime Error:|LogScript: (Error|Warning):') {
            throw "Runtime fault in $role. See $run"
        }
        if (($Scenario -ne 'Planned' -or $role -ne 'Backup') -and $log.Contains('Replacement host ready')) { throw "Unexpected host $role" }
    }
    $result.passed = $true
} finally {
    foreach ($process in $instances.Values) {
        if (!$process.HasExited) { $process.Kill() }
        $null = $process.WaitForExit(10000)
    }
    $result | ConvertTo-Json | Set-Content "$run/Results.json"
    Write-Host "Migration test evidence in $run"
}

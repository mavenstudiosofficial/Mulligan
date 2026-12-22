#Requires -Version 7.0
<#
.SYNOPSIS
Runs a local headless listen-server smoke test with isolated profiles and logs.
.DESCRIPTION
Starts one host and adds clients one at a time, using direct IP joins and the
Null RHI. Unreal ensures and Blueprint runtime errors fail the run after the
per-instance diagnostics have been written to Summary.json.
.PARAMETER TravelAfterSeconds
Schedules dungeon travel after the corresponding number of game frames at a
maximum of 30 frames per second. Allow enough time for all clients to join.
.PARAMETER UseLobbyTravel
Tries the lobby GameMode's Blueprint travel event before the servertravel command.
.PARAMETER ReconnectAllClients
Restarts each guest in turn with its original profile and verifies its returned map.
.EXAMPLE
pwsh -File Scripts/MultiplayerSmoke.ps1 -Players 4
.EXAMPLE
pwsh -File Scripts/MultiplayerSmoke.ps1 -Players 4 -TravelAfterSeconds 240 -UseLobbyTravel -FullCapacitySeconds 60
#>
[CmdletBinding()]
param(
    [ValidateRange(1, 16)]
    [int] $Players = 4,
    [ValidateRange(1024, 65535)]
    [int] $Port = 17887,
    [ValidateRange(1, 600)]
    [int] $SecondsPerStep = 20,
    [ValidateRange(10, 1800)]
    [int] $StartupTimeoutSeconds = 240,
    [string] $Map = '/Game/ProjectSneak/Levels/Lvl_TutoHub',
    [string] $EnginePath,
    [string] $ProjectPath,
    [ValidateRange(0, 1800)]
    [int] $TravelAfterSeconds,
    [switch] $UseLobbyTravel,
    [ValidateRange(0, 1800)]
    [int] $FullCapacitySeconds,
    [switch] $SkipReconnect,
    [switch] $ReconnectAllClients
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$projectFile = Join-Path $projectRoot 'ProjectSneak.uproject'
if ($ProjectPath) {
    $projectFile = (Resolve-Path -LiteralPath $ProjectPath).Path
}
if (-not $EnginePath) {
    $engineVersion = (Get-Content -Raw -LiteralPath $projectFile | ConvertFrom-Json).EngineAssociation
    $EnginePath = (Get-ItemProperty -LiteralPath "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$engineVersion").InstalledDirectory
}
$editorPath = Join-Path $EnginePath 'Engine\Binaries\Win64\UnrealEditor.exe'
if (-not (Test-Path -LiteralPath $editorPath -PathType Leaf)) {
    throw "Unreal Editor does not exist at '$editorPath'. Pass -EnginePath with the Unreal installation directory."
}

$runName = "$(Get-Date -Format 'yyyyMMdd-HHmmss')-$Port-$PID"
$runDirectory = (New-Item -ItemType Directory -Force -Path (Join-Path $projectRoot "Saved\MultiplayerSmoke\$runName")).FullName
$derivedDataCache = (New-Item -ItemType Directory -Force -Path (Join-Path $projectRoot 'Saved\MultiplayerSmoke\DerivedDataCache')).FullName
$instances = [System.Collections.Generic.List[object]]::new()
$steps = [System.Collections.Generic.List[object]]::new()
$crashPattern = 'Fatal error:|Unhandled Exception:|Assertion failed:|=== Critical error:'
$ensurePattern = 'Ensure condition failed:'
# The Blueprint VM can report exceptions under LogScript in a headless game.
$vmException = 'Accessed None|Attempt(?:ed)? to (?:access|assign|reference)\b|Infinite script recursion|Runaway loop detected'
$blueprintPattern = "(?:Blueprint Runtime Error:|LogScript: Error:|LogScript: Warning: (?:$vmException))"
$mapLoadedPattern = 'LogGlobalStatus: UEngine::LoadMap Load map complete (?<Map>/Game/[^\s]+)'
$hostListeningPattern = "IpNetDriver listening on port $Port(?:\s|$)"
$hostJoinPattern = 'LogNet: Join succeeded:'
$clientWelcomePattern = 'LogNet: Welcomed by server \(Level: (?<Map>/Game/[^,]+),'
$connectionFailurePattern = 'UEngine::BroadcastNetworkFailure: FailureType = [^,]+'
$travelFailurePattern = 'LogNet: Warning: Travel Failure: \[[^\]]+\]'
$dungeonMap = '/Game/ProjectSneak/Levels/Lvl_DungeonFloor_Master'
$travelStartPattern = 'LogWorld: SeamlessTravel to: ' + [regex]::Escape($dungeonMap) + '(?:\s|$)'
$maxFPS = 30
$travelMacro = $null
$fallbackMacro = $null
$travelMacrosCleared = $false
$travelTrigger = $null
$failure = $null

function Start-SmokeInstance([string] $Name, [string] $Url, [string] $ProfilePath) {
    $instanceDirectory = (New-Item -ItemType Directory -Path (Join-Path $runDirectory $Name)).FullName
    $profile = if ($ProfilePath) { $ProfilePath } else { $instanceDirectory }
    $shaderDirectory = (New-Item -ItemType Directory -Path (Join-Path $instanceDirectory 'Shaders')).FullName
    $logPath = Join-Path $runDirectory "$Name.log"

    $startInfo = [System.Diagnostics.ProcessStartInfo]::new($editorPath)
    $startInfo.WorkingDirectory = Split-Path -Parent $projectFile
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.WindowStyle = [System.Diagnostics.ProcessWindowStyle]::Hidden
    $arguments = @(
        '"{0}"' -f $projectFile
        '"{0}"' -f $Url
        '-game', '-NoSteam', '-nullrhi', '-RenderOffScreen', '-nosound', "-Port=$Port", '-MULTIHOME=127.0.0.1',
        '-NoSplash', '-NoSourceControl', '-unattended', '-NoCrashDialog', '-LogCmds="LogPlayerManagement Log"',
        '-DDC=NoZenLocalFallback', '-SharedDataCachePath=None', '-DDC-ForceMemoryCache',
        '-LocalDataCachePath="{0}"' -f $derivedDataCache
        '-UserDir="{0}"' -f $profile
        '-AbsLog="{0}"' -f $logPath
        '-ShaderWorkingDir="{0}"' -f $shaderDirectory
    )
    $execCommands = "t.MaxFPS $maxFPS"
    if ($Name -eq 'Host' -and $TravelAfterSeconds -gt 0) {
        # Start the profiler after engine initialization so the Null RHI is ready.
        $travelFrame = $TravelAfterSeconds * $maxFPS
        if ($travelMacro) {
            $fallbackFrame = $travelFrame + 30 * $maxFPS
            $execCommands += ",CsvProfile Frames=$($fallbackFrame + 10)"
            $arguments += '-csvExecCmds="{0}:exec {1},{2}:exec {3}"' -f $travelFrame, $travelMacro, $fallbackFrame, $fallbackMacro
        } else {
            $execCommands += ",CsvProfile Frames=$($travelFrame + 10)"
            $arguments += '-csvExecCmds="{0}:servertravel {1}"' -f $travelFrame, $dungeonMap
        }
        $arguments += '-csvAllCategoriesDisabled'
    }
    $arguments += '-ExecCmds="{0}"' -f $execCommands
    $startInfo.Arguments = $arguments -join ' '

    $instance = [pscustomobject]@{
        Name = $Name
        Process = [System.Diagnostics.Process]::Start($startInfo)
        LogPath = $logPath
        Profile = $profile
        StoppedByHarness = $false
        JoinedMap = $null
    }
    $instances.Add($instance)
    Write-Host "Started $Name ($($instance.Process.Id))."
    return $instance
}

function Get-SmokeLogPath($Instance) {
    if (Test-Path -LiteralPath $Instance.LogPath -PathType Leaf) {
        return $Instance.LogPath
    }
    if ($Instance.Process.HasExited) {
        $crashDirectory = Join-Path $Instance.Profile 'Saved\Crashes'
        if (Test-Path -LiteralPath $crashDirectory -PathType Container) {
            $crashLog = Get-ChildItem -LiteralPath $crashDirectory -Recurse -File -Filter "$($Instance.Name).log" |
                Sort-Object LastWriteTime -Descending | Select-Object -First 1
            return $crashLog.FullName
        }
    }
}

function Get-SmokeLog($Instance) {
    $path = Get-SmokeLogPath $Instance
    if ($path) {
        return [string] (Get-Content -LiteralPath $path -Raw)
    }
    return ''
}

function Stop-SmokeInstance($Instance) {
    if (-not $Instance.Process.HasExited) {
        $Instance.Process.Kill()
        $Instance.StoppedByHarness = $true
        if (-not $Instance.Process.WaitForExit(10000)) {
            throw "$($Instance.Name) did not stop."
        }
    }
}

function Test-InstancesHealthy {
    foreach ($instance in $instances) {
        if ($instance.StoppedByHarness) {
            continue
        }
        if ($instance.Process.HasExited) {
            $diagnosticPath = Get-SmokeLogPath $instance
            throw "$($instance.Name) exited unexpectedly with code $($instance.Process.ExitCode). Log: $diagnosticPath"
        }
        $log = Get-SmokeLog $instance
        if ($instance.Name -eq 'Host' -and $travelMacro -and -not $travelMacrosCleared -and $log -match $travelStartPattern) {
            Clear-Content -LiteralPath @($travelMacro, $fallbackMacro)
            $script:travelMacrosCleared = $true
        }
        $fatal = [regex]::Match($log, $crashPattern)
        if ($fatal.Success) {
            throw "$($instance.Name) logged '$($fatal.Value)'. See $($instance.LogPath)."
        }
        $travelFailure = [regex]::Match($log, $travelFailurePattern)
        if ($travelFailure.Success) {
            throw "$($instance.Name) logged '$($travelFailure.Value)'. See $($instance.LogPath)."
        }
        if ($instance.Name -ne 'Host') {
            $connectionFailure = [regex]::Match($log, $connectionFailurePattern)
            if ($connectionFailure.Success) {
                throw "$($instance.Name) logged '$($connectionFailure.Value)'. See $($instance.LogPath)."
            }
        }
    }
}

function Wait-SmokeCondition([string] $Description, [int] $TimeoutSeconds, [scriptblock] $Condition) {
    $timer = [System.Diagnostics.Stopwatch]::StartNew()
    do {
        Test-InstancesHealthy
        if (& $Condition) {
            return
        }
        Start-Sleep -Seconds 1
    } while ($timer.Elapsed.TotalSeconds -lt $TimeoutSeconds)
    throw "Timed out after ${TimeoutSeconds}s waiting for $Description."
}

function Watch-SmokeStep([int] $PlayerCount, [string] $Scenario, [int] $Duration = $SecondsPerStep) {
    $timer = [System.Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt $Duration) {
        Test-InstancesHealthy
        Start-Sleep -Seconds 1
    }
    Test-InstancesHealthy
    $liveInstances = @($instances | Where-Object { -not $_.StoppedByHarness })
    $workingSetBytes = ($liveInstances | ForEach-Object {
        $_.Process.Refresh()
        $_.Process.WorkingSet64
    } | Measure-Object -Sum).Sum
    $steps.Add([pscustomobject]@{
        Players = $PlayerCount
        Scenario = $Scenario
        Seconds = $Duration
        JoinedMaps = @($liveInstances | ForEach-Object JoinedMap)
        WorkingSetMiB = [math]::Round($workingSetBytes / 1MB)
    })
    Write-Host "$PlayerCount player(s) survived $Scenario for ${Duration}s."
}

function Wait-SmokeClient($Client, [int] $ExpectedJoins) {
    Wait-SmokeCondition "$($Client.Name) to join and load the server's map" $StartupTimeoutSeconds {
        $clientLog = Get-SmokeLog $Client
        $welcome = [regex]::Match($clientLog, $clientWelcomePattern)
        if (-not $welcome.Success) {
            return $false
        }
        $joinedMap = $welcome.Groups['Map'].Value
        if ([regex]::Match($clientLog, $mapLoadedPattern).Groups['Map'].Value -eq $joinedMap -and
            [regex]::Matches((Get-SmokeLog $listenHost), $hostJoinPattern).Count -ge $ExpectedJoins) {
            $Client.JoinedMap = $joinedMap
            return $true
        }
        return $false
    }
}

function Wait-SmokeDungeonTravel {
    $travelCompletePattern = 'LogWorld: ----SeamlessTravel finished'
    foreach ($instance in $instances) {
        if ($instance.JoinedMap -ne $Map) {
            throw "$($instance.Name) joined $($instance.JoinedMap) after the scheduled travel. Increase -TravelAfterSeconds."
        }
    }
    Wait-SmokeCondition 'the full session to travel to the dungeon' ($TravelAfterSeconds + $StartupTimeoutSeconds) {
        foreach ($instance in $instances) {
            $log = Get-SmokeLog $instance
            if ($log -notmatch $travelStartPattern -or $log -notmatch $travelCompletePattern) {
                return $false
            }
        }
        return $true
    }
    foreach ($instance in $instances) {
        $instance.JoinedMap = $dungeonMap
    }
    $script:travelTrigger = 'servertravel command'
    if ($travelMacro) {
        $hostLog = Get-SmokeLog $listenHost
        $travelAt = [regex]::Match($hostLog, $travelStartPattern).Index
        $macroAt = $hostLog.IndexOf("Execing $travelMacro", [StringComparison]::OrdinalIgnoreCase)
        $fallbackAt = $hostLog.IndexOf("Execing $fallbackMacro", [StringComparison]::OrdinalIgnoreCase)
        # The ke command logs success after its Blueprint event returns. ServerTravel can
        # therefore appear first, on the same frame, in logs without LogPlayerManagement.
        $travelLine = [regex]::Match($hostLog, "(?m)^\[[^\]]+\]\[(?<frame>\s*\d+)\]$travelStartPattern")
        $eventCompleted = $false
        if ($travelLine.Success) {
            $nextLines = ($hostLog.Substring($travelLine.Index) -split '\r?\n', 12)[0..10] -join "`n"
            $frame = [regex]::Escape($travelLine.Groups['frame'].Value)
            $eventCompleted = $nextLines -match "(?m)^\[[^\]]+\]\[$frame\]Called .*Server Travel To Main Dungeon.*\([1-9]\d* succeeded\)"
        }
        if ($fallbackAt -ge 0 -and $fallbackAt -lt $travelAt) {
            $script:travelTrigger = 'servertravel command'
        } elseif (($macroAt -ge 0 -and $macroAt -lt $travelAt) -or $eventCompleted) {
            $script:travelTrigger = 'Blueprint lobby travel event'
        } else {
            $script:travelTrigger = 'game-initiated lobby travel'
        }
    }
    Write-Host "Dungeon travel triggered by $travelTrigger."
    Watch-SmokeStep $Players 'seamless travel to the dungeon'
}

Write-Host "Writing logs to $runDirectory."
try {
    if ($UseLobbyTravel -and $TravelAfterSeconds -gt 0) {
        # Unreal's CSV argument parser cannot carry the Blueprint event's nested quotes.
        # Its console macro loader accepts an unquoted absolute path containing "Binaries".
        $macroDirectory = [System.IO.Path]::GetTempPath()
        if ($macroDirectory -match '\s') {
            Write-Warning 'The Unreal console macro needs a temporary directory without spaces. Using the servertravel command.'
        } else {
            $travelMacro = Join-Path $macroDirectory "MulliganKeepBinaries-$runName-travel.txt"
            $fallbackMacro = Join-Path $macroDirectory "MulliganKeepBinaries-$runName-fallback.txt"
            'ke BP_ProjectSneakGameMode_C "Server Travel To Main Dungeon"' | Set-Content -LiteralPath $travelMacro
            "servertravel $dungeonMap" | Set-Content -LiteralPath $fallbackMacro
        }
    }
    $listenHost = Start-SmokeInstance 'Host' "${Map}?listen"
    Wait-SmokeCondition "the host to load $Map and listen on UDP $Port" $StartupTimeoutSeconds {
        $hostLog = Get-SmokeLog $listenHost
        $hostLog -match $hostListeningPattern -and [regex]::Match($hostLog, $mapLoadedPattern).Groups['Map'].Value -eq $Map
    }
    $listenHost.JoinedMap = $Map
    Watch-SmokeStep 1 'listen host startup'

    for ($count = 2; $count -le $Players; $count++) {
        $client = Start-SmokeInstance "Client$count" "127.0.0.1:${Port}?Name=SmokeClient$count"
        Wait-SmokeClient $client ($count - 1)
        Watch-SmokeStep $count 'client join'
    }

    if ($TravelAfterSeconds -gt 0) {
        Wait-SmokeDungeonTravel
    }

    if ($Players -gt 1 -and -not $SkipReconnect) {
        $disconnectPattern = 'LogNet: UNetConnection::Close:'
        $clientsToReconnect = if ($ReconnectAllClients) {
            $instances | Where-Object Name -ne 'Host'
        } else {
            $client
        }
        $expectedJoins = $Players - 1
        foreach ($guest in $clientsToReconnect) {
            $disconnects = [regex]::Matches((Get-SmokeLog $listenHost), $disconnectPattern).Count
            Stop-SmokeInstance $guest
            Wait-SmokeCondition "$($guest.Name) connection to close on the host" 120 {
                [regex]::Matches((Get-SmokeLog $listenHost), $disconnectPattern).Count -gt $disconnects
            }
            $client = Start-SmokeInstance "$($guest.Name)Rejoin" "127.0.0.1:${Port}?Name=Smoke$($guest.Name)" $guest.Profile
            Wait-SmokeClient $client (++$expectedJoins)
            if ($client.JoinedMap -ne $guest.JoinedMap) {
                throw "$($guest.Name) rejoined $($client.JoinedMap), expected $($guest.JoinedMap)."
            }
            Watch-SmokeStep $Players "$($guest.Name) disconnect and rejoin"
        }
    }
    if ($FullCapacitySeconds -gt 0) {
        Watch-SmokeStep $Players 'the full player count' $FullCapacitySeconds
    }
} catch {
    $failure = $_.Exception.Message
} finally {
    for ($index = $instances.Count - 1; $index -ge 0; $index--) {
        try {
            Stop-SmokeInstance $instances[$index]
        } catch {
            if (-not $failure) {
                $failure = $_.Exception.Message
            }
        }
    }
    $results = @(
        foreach ($instance in $instances) {
            $log = Get-SmokeLog $instance
            $ensures = [regex]::Matches($log, "$($ensurePattern)[^\r\n]*")
            $blueprintErrors = [regex]::Matches($log, "$($blueprintPattern)[^\r\n]*")
            [pscustomobject]@{
                Name = $instance.Name
                LogPath = Get-SmokeLogPath $instance
                JoinedMap = $instance.JoinedMap
                HostJoins = [regex]::Matches($log, $hostJoinPattern).Count
                ClientWelcomes = [regex]::Matches($log, $clientWelcomePattern).Count
                FatalMarkers = [regex]::Matches($log, $crashPattern).Count
                Ensures = $ensures.Count
                EnsureExamples = @($ensures.Value | Select-Object -Unique -First 5)
                NetworkFailures = [regex]::Matches($log, $connectionFailurePattern).Count
                TravelFailures = [regex]::Matches($log, $travelFailurePattern).Count
                BlueprintErrors = $blueprintErrors.Count
                BlueprintExamples = @($blueprintErrors.Value | Select-Object -Unique -First 5)
            }
        }
    )
    $failureReasons = @(
        if ($failure) { $failure }
        foreach ($result in $results) {
            if ($result.Ensures -gt 0 -or $result.BlueprintErrors -gt 0) {
                "$($result.Name) logged $($result.Ensures) Unreal ensure(s) and $($result.BlueprintErrors) Blueprint runtime error(s)."
            }
        }
    )
    if ($failureReasons.Count -gt 0) { $failure = $failureReasons -join ' ' }
    foreach ($macro in @($travelMacro, $fallbackMacro)) {
        if ($macro -and (Test-Path -LiteralPath $macro -PathType Leaf)) {
            Remove-Item -LiteralPath $macro
        }
    }
    [pscustomobject]@{
        Map = $Map
        ProjectPath = $projectFile
        Players = $Players
        Port = $Port
        TravelAfterSeconds = $TravelAfterSeconds
        TravelTrigger = $travelTrigger
        Failure = $failure
        CompletedSteps = $steps.ToArray()
        Instances = $results
    } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $runDirectory 'Summary.json')
    $results | Format-Table Name, HostJoins, ClientWelcomes, FatalMarkers, Ensures, BlueprintErrors
}

if ($failure) {
    throw $failure
}

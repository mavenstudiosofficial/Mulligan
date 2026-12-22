param([Parameter(Mandatory)] [string] $BuildRoot)

$ErrorActionPreference = 'Stop'
$folders = @('UAT', 'Logs') | ForEach-Object { Join-Path $BuildRoot $_ } |
    Where-Object { Test-Path -LiteralPath $_ -PathType Container }
$files = @($folders | ForEach-Object { Get-ChildItem -LiteralPath $_ -File })
if (!($files | Where-Object Name -eq 'Log.json')) {
    throw "UAT's structured log is missing from $BuildRoot."
}
if (!($files | Where-Object Name -like 'Cook-*.txt')) {
    throw "No cook log found in $BuildRoot."
}

# UAT and UBT record the authoritative event level in JSON Lines. Child tools
# also write raw logs, including cooker messages that never reach the console.
$diagnostics = [Collections.Generic.Dictionary[string,string]]::new()
$uatCompleted = $false
$textPattern = '(?i)(?:^|:\s*|\]\s*|\)\s*)\s*(?:fatal(?:\s+error)?|warning|error)(?:\s+[a-z]+\d+)?\s*:'
$missingActorImport = 'LogStreaming:\s*Display:\s*ImportPackages:\s*SkipPackage:\s+/Game/__ExternalActors__/\S+ .*? - Skipping non mounted imported package /Game/\S+'
foreach ($file in $files) {
    $isJson = $file.Extension -eq '.json'
    $isCook = $file.Name -like 'Cook-*.txt'
    if (!$isJson -and $file.Name -notmatch '^(?:Log|Cook-.*|UB[AT]-.*|UHT-.*|UnrealPak.*)\.txt$') {
        continue
    }
    $number = 0
    $hasCookSummary = $false
    foreach ($line in [IO.File]::ReadLines($file.FullName)) {
        $number++
        $message = $null
        if ($isJson) {
            if ($file.Name -eq 'Log.json' -and $line -match '"message"\s*:\s*"AutomationTool exiting with ExitCode=0\b') {
                $uatCompleted = $true
            }
            if ($line -match '"level"\s*:\s*"(?:Warning|Error|Critical|Fatal)"') {
                $message = ($line | ConvertFrom-Json).message
            }
        } elseif ($line -match 'LogInit:\s*Display:\s*(?:Success|Failure)\s*-\s*(\d+) error\(s\),\s*(\d+) warning\(s\)') {
            $hasCookSummary = $true
            if ([int]$Matches[1] -gt 0 -or [int]$Matches[2] -gt 0) { $message = $line }
        } elseif ($line -match $textPattern) {
            $message = $line
        } elseif ($isCook -and $line -match $missingActorImport) {
            $message = "A placed level actor lost a project asset during cooking.`n$line"
        }
        if ($message -and !$diagnostics.ContainsKey($message)) {
            $diagnostics.Add($message, ('{0}:{1}' -f $file.FullName, $number))
        }
    }
    if ($isCook -and !$hasCookSummary) {
        throw "Could not verify the cook totals in $($file.FullName)."
    }
}

if ($diagnostics.Count) {
    foreach ($item in $diagnostics.GetEnumerator()) {
        Write-Host ('{0}  {1}' -f $item.Value, $item.Key)
    }
    if ($diagnostics.Keys -match 'Failed to set completion port for job object "UE\.ShaderCompileWorker\.JobGroup"') {
        Write-Host 'Unreal uses a shared Windows job for shader workers. If a game or Editor session overlapped this cook, end that session and rerun the batch.'
    }
    exit 1
}
if (!$uatCompleted) {
    throw "Could not verify UAT completion in $BuildRoot."
}
Write-Host 'Build, cook and packaging diagnostics: 0 warnings, 0 errors.'

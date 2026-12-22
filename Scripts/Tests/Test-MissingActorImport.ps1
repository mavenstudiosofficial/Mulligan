# Runs the actual shipping validator against an otherwise successful cook.
$ErrorActionPreference = 'Stop'
$validator = Join-Path $PSScriptRoot '../Test-ShippingDiagnostics.ps1'
$root = Join-Path ([IO.Path]::GetTempPath()) ('MulliganImportTest-' + [Guid]::NewGuid())
$uat = New-Item -ItemType Directory -Path (Join-Path $root 'UAT') -Force
$cook = Join-Path $uat.FullName 'Cook-Fixture.txt'
$json = Join-Path $uat.FullName 'Log.json'
$summary = 'LogInit: Display: Success - 0 error(s), 0 warning(s)'
$line = 'LogStreaming: Display: ImportPackages: SkipPackage: /Game/__ExternalActors__/ProjectSneak/Levels/Lvl_Dungeon_Tutorial/5/E5/YPU7250966GKPM759JYQ39 (0xED6FE1A47E0D46EF) /Game/__ExternalActors__/ProjectSneak/Levels/Lvl_Dungeon_Tutorial/5/E5/YPU7250966GKPM759JYQ39 (0xED6FE1A47E0D46EF) - Skipping non mounted imported package /Game/Medieval_Stylized_Dungeon/Meshes/Props/SM_Candles_3_nolight (0x50166B6CBBA8294A)'
try {
    Set-Content -LiteralPath $json -Value '{"level":"Information","message":"AutomationTool exiting with ExitCode=0 (Success)"}'
    @('LogStreaming: Display: ImportPackages: Package loaded', $line.Replace('package /Game/', 'package /Engine/EditorMaterials/'), $line.Replace('/Game/__ExternalActors__/', '/Game/Tools/'), $summary) | Set-Content -LiteralPath $cook
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $validator -BuildRoot $root
    if ($LASTEXITCODE -ne 0) { throw 'The validator rejected an unrelated Display message.' }

    @($line, $summary) | Set-Content -LiteralPath $cook
    $output = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $validator -BuildRoot $root
    if ($LASTEXITCODE -ne 1 -or $output -notcontains $line -or !($output -match 'placed level actor')) {
        throw 'The validator did not report the original missing project import and its gameplay consequence.'
    }
    Write-Host 'Placed-actor import fixtures passed.'
} finally {
    Remove-Item -LiteralPath $cook,$json -Force -ErrorAction SilentlyContinue
    [IO.Directory]::Delete($uat.FullName)
    [IO.Directory]::Delete($root)
}

param(
    [Parameter(Mandatory)] [string] $EngineRoot,
    [Parameter(Mandatory)] [string] $ProjectFile,
    [Parameter(Mandatory)] [string] $OutputFile,
    [switch] $FullCook
)

$ErrorActionPreference = 'Stop'
$profileName = 'KEEP_83C993FD4C4953181C228590E2801340.ulp2'
$source = Join-Path $EngineRoot "Engine\Programs\UnrealFrontend\Profiles\$profileName"
if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
    $source = Join-Path $PSScriptRoot 'KeepShipping.json'
    Write-Host 'The installed Keep profile was not found. Using the project copy.'
}

# The UE 5.5 profile contains an empty cmdline property name; Windows PowerShell's
# ConvertFrom-Json cannot read that property. Match UAT's dictionary representation.
Add-Type -AssemblyName System.Web.Extensions
$json = New-Object System.Web.Script.Serialization.JavaScriptSerializer
$launcher = $json.DeserializeObject([IO.File]::ReadAllText($source))
if ($launcher.scripts.Count -ne 1 -or $launcher.scripts[0].script -cne 'BuildCookRun') {
    throw "Expected one BuildCookRun script in '$source'."
}
$recipe = $launcher.scripts[0]
if ((@($recipe.clientconfig) -join '+') -ne 'Shipping' -or
    (@($recipe.platform) -join '+') -ne 'Win64' -or -not $recipe.stage -or -not $recipe.package) {
    throw "The Keep profile in '$source' must package and stage a Win64 Shipping game."
}

# The Launcher saves absolute project/editor paths. Point this run at the selected checkout.
$recipe['project'] = [IO.Path]::GetFullPath($ProjectFile)
$recipe['unrealexe'] = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'

# Project Launcher saves short map names. Both floors contain an SCL_END world.
# Pass both package paths explicitly so UE does not select an arbitrary match.
if (@($recipe.map) -contains 'SCL_END') {
    $recipe['map'] = @($recipe.map | ForEach-Object {
        if ($_ -eq 'SCL_END') {
            '/Game/ProjectSneak/Levels/StructureCardLevels/Floor1_SCL/SCL_END'
            '/Game/ProjectSneak/Levels/StructureCardLevels/Floor2_SCL/SCL_END'
        } else {
            $_
        }
    } | Select-Object -Unique)
    Write-Host 'Keep selected SCL_END. Including the floor-one and floor-two maps.'
}

if ($FullCook) {
    $recipe['iterativecooking'] = $false
    $recipe['iteratesharedcookedbuild'] = $false
    $recipe['CookOutputDir'] = Join-Path ([IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($OutputFile))) 'Cooked\Windows'
    Write-Host "Full cook directory: $($recipe['CookOutputDir'])"
}

# UE 5.5 omits false switches when expanding a JSON profile. Set the negative switches
# when necessary so defaults in UAT or DefaultGame.ini cannot change these choices.
[void] $recipe.Remove('ForDistribution')
$recipe['distribution'] = [bool] $launcher.ForDistribution
$recipe['iostore'] = [bool] $launcher.UseIoStore
$recipe['skipiostore'] = -not $launcher.UseIoStore
$recipe['prereqs'] = [bool] $launcher.IncludePrerequisites
$recipe['unversionedcookedcontent'] = [bool] $launcher.CookUnversioned
$recipe['versioncookedcontent'] = -not $launcher.CookUnversioned
if ($launcher.CookedCultures.Count -gt 0) {
    $recipe['CookCultures'] = $launcher.CookedCultures -join ','
}

# The batch file owns the unique output directory, including when the Launcher profile
# has a saved staging directory on the machine where it was authored.
[void] $recipe.Remove('stagingdirectory')
$effective = @{ scripts = @($recipe) }
$content = ConvertTo-Json -InputObject $effective -Depth 12
[IO.File]::WriteAllText($OutputFile, $content, [Text.UTF8Encoding]::new($false))
Write-Host "Shipping profile: $source"

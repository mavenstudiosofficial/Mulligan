@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "RESULT=1"
set "WAIT_AT_END=1"
set "ENGINE_ROOT="
set "FULL_COOK="

:Arguments
if "%~1"=="" goto :Configure
if /I "%~1"=="--help" goto :Usage
if /I "%~1"=="--no-pause" (
    set "WAIT_AT_END="
) else if /I "%~1"=="--full-cook" (
    set "FULL_COOK=-FullCook"
) else (
    if defined ENGINE_ROOT goto :UsageError
    set "ENGINE_ROOT=%~1"
)
shift /1
goto :Arguments

:Configure
for %%I in ("%~dp0.") do set "PROJECT_ROOT=%%~fI"
set "PROJECT_FILE=%PROJECT_ROOT%\ProjectSneak.uproject"
if not defined ENGINE_ROOT set "ENGINE_ROOT=%UE_ENGINE_ROOT%"
if not defined ENGINE_ROOT (
    for /f "tokens=2,*" %%A in ('reg query "HKLM\SOFTWARE\EpicGames\Unreal Engine\5.5" /v InstalledDirectory /reg:64 2^>nul') do (
        if /I "%%A"=="REG_SZ" set "ENGINE_ROOT=%%B"
    )
)
if not defined ENGINE_ROOT set "ENGINE_ROOT=%ProgramFiles%\Epic Games\UE_5.5"
for %%I in ("%ENGINE_ROOT%") do set "ENGINE_ROOT=%%~fI"
set "RUN_UAT=%ENGINE_ROOT%\Engine\Build\BatchFiles\RunUAT.bat"
if not exist "%RUN_UAT%" (
    echo Unreal Engine 5.5 was not found at "%ENGINE_ROOT%".
    echo Run BuildShipping.bat "Path\To\UE_5.5" to specify the installation.
    goto :Finish
)
if not exist "%PROJECT_FILE%" (
    echo Project file not found at "%PROJECT_FILE%".
    goto :Finish
)

set "BUILD_ID="
for /f %%I in ('powershell.exe -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmmss-fff"') do set "BUILD_ID=%%I"
if not defined BUILD_ID goto :Finish
set "BUILD_ROOT=%PROJECT_ROOT%\Saved\ShippingBuilds\%BUILD_ID%"
set "PACKAGE_DIR=%BUILD_ROOT%\Package\Windows"
set "GAME=%PACKAGE_DIR%\ProjectSneak.exe"
set "uebp_LogFolder=%BUILD_ROOT%\UAT"
set "uebp_FinalLogFolder=%BUILD_ROOT%\Logs"
set "uebp_EngineSavedFolder=%BUILD_ROOT%\EngineSaved"
set "SHADER_DIR=%BUILD_ROOT%\Shaders"
mkdir "%BUILD_ROOT%"
if errorlevel 1 goto :Finish
mkdir "%uebp_LogFolder%" "%uebp_FinalLogFolder%" "%uebp_EngineSavedFolder%" "%SHADER_DIR%"
if errorlevel 1 goto :Finish

set "UAT_PROFILE=%BUILD_ROOT%\KeepShipping.json"
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%PROJECT_ROOT%\Scripts\PrepareShippingProfile.ps1" -EngineRoot "%ENGINE_ROOT%" -ProjectFile "%PROJECT_FILE%" -OutputFile "%UAT_PROFILE%" %FULL_COOK%
if errorlevel 1 goto :Finish
if not defined UE-LocalDataCachePath set "UE-LocalDataCachePath=%PROJECT_ROOT%\DerivedDataCache"

rem UAT resolves the stage marker from -rootdirectory. Honor an explicit engine view.
set "STAGE_ROOT_ARGS="
if defined uebp_LOCAL_ROOT set STAGE_ROOT_ARGS=-rootdirectory="%uebp_LOCAL_ROOT%" -ini:Engine:[/Script/BuildSettings.BuildSettings]:DefaultEditorTarget=ProjectSneakEditor
rem UAT trims trailing quotes in this argument; leave the final flag after the shader path.
echo Building Win64 Shipping in "%PACKAGE_DIR%".
call "%RUN_UAT%" BuildCookRun %STAGE_ROOT_ARGS% -profile="%UAT_PROFILE%" ^
    -stagingdirectory="%BUILD_ROOT%\Package" ^
    -AdditionalCookerOptions="-DDC=NoZenLocalFallback -SharedDataCachePath=None -ShaderWorkingDir=\"%SHADER_DIR%\" -NoSplash" ^
    -UbtArgs="-NoUBA -NoUBALocal" -unattended -noturnkeyvariables
set "RESULT=%ERRORLEVEL%"
if not "%RESULT%"=="0" goto :BuildFailed
if not exist "%GAME%" (
    echo Packaging reported success, but the executable is missing: "%GAME%"
    set "RESULT=1"
    goto :Finish
)
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%PROJECT_ROOT%\Scripts\Test-ShippingDiagnostics.ps1" -BuildRoot "%BUILD_ROOT%"
if errorlevel 1 (
    echo Shipping validation failed. Review the diagnostics above.
    echo Staged files: "%PACKAGE_DIR%"
    set "RESULT=1"
    goto :Finish
)
echo.
echo Shipping build complete.
echo Build folder: "%PACKAGE_DIR%"
echo Run:          "%GAME%"
goto :Finish

:UsageError
echo Expected one optional Unreal Engine installation path, --full-cook, and --no-pause.
goto :Finish

:Usage
echo BuildShipping.bat [Unreal Engine 5.5 installation path] [--full-cook] [--no-pause]
echo Uses the Keep Project Launcher profile to package a Windows Shipping build.
echo --full-cook recooks selected content into a fresh directory within this build.
echo Packages go under Saved\ShippingBuilds in a new folder for each run.
exit /b 0

:BuildFailed
echo Shipping build failed with code %RESULT%.
if exist "%uebp_FinalLogFolder%\Log.txt" (
    echo Log: "%uebp_FinalLogFolder%\Log.txt"
) else if exist "%uebp_LogFolder%\Log.txt" (
    echo Log: "%uebp_LogFolder%\Log.txt"
) else (
    echo UAT stopped before writing its log. Build folder: "%BUILD_ROOT%"
)

:Finish
if defined WAIT_AT_END pause
exit /b %RESULT%

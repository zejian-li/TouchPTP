@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "ps=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if exist "%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe" set "ps=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
if "%~1"=="" goto menu
if not "%~2"=="" goto usage
for %%A in (Detect Preflight DryRun Status Prepare Sign Discard Probe Install Finish AppInstall Open Geometry Remove AppRemove Help) do if /i "%~1"=="%%A" (
    "%ps%" -NoLogo -NoProfile -ExecutionPolicy RemoteSigned -File "%~dp0Setup.ps1" -Action %%A
    exit /b
)
:usage
echo Usage: Setup.cmd [Detect ^| Preflight ^| DryRun ^| Status ^| Prepare ^| Sign ^| Discard ^| Probe ^| Install ^| Finish ^| AppInstall ^| Open ^| Geometry ^| Remove ^| AppRemove ^| Help]
exit /b 2
:menu
"%ps%" -NoLogo -NoProfile -ExecutionPolicy RemoteSigned -File "%~dp0Setup.ps1" -Action Menu
if errorlevel 1 pause
exit /b

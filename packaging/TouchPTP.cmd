@echo off
setlocal
set "action="
for %%A in (Prepare Sign Discard Probe Install Status Remove) do if /i "%~1"=="%%A" set "action=%%A"
if not defined action (
  echo Run in an elevated PowerShell or Command Prompt from this folder.
  echo Usage: TouchPTP.cmd Prepare ^| Sign ^| Discard ^| Probe ^| Install ^| Status ^| Remove
  exit /b 2
)
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy RemoteSigned -File "%~dp0TestDriver.ps1" -Action %action%
exit /b %errorlevel%

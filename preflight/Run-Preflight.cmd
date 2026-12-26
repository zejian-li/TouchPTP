@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "report=%~dp0TouchPTP-report.txt"
if exist "%report%" set "report=%~dp0TouchPTP-report-%RANDOM%-%RANDOM%.txt"
if exist "%report%" goto failed
if not exist "%~dp0Preflight.exe" goto failed
"%~dp0Preflight.exe" --report > "%report%"
set "result=%ERRORLEVEL%"
if not exist "%report%" goto failed
for %%F in ("%report%") do if %%~zF EQU 0 goto failed
type "%report%"
echo.
echo Please share the report, including any rejection or query error.
echo Saved to "%report%"
echo.
pause
exit /b %result%
:failed
echo Could not run the diagnostic or save the report.
echo Extract the complete ZIP to a writable folder and try again.
echo You can also run Preflight.exe directly to view the output.
pause
exit /b 2

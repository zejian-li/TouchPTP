@echo off
setlocal EnableExtensions DisableDelayedExpansion
if /I "%~1"=="diagnostics" goto build
if /I "%~1"=="all" goto build
echo In an x64 Visual Studio developer prompt, run tools\build.cmd diagnostics or tools\build.cmd all
exit /b 2
:build
pushd "%~dp0.." || exit /b 1
python -B tools\profiles.py --check || goto fail
if not exist out mkdir out
if not exist out goto fail
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /Foout\Preflight.obj /Feout\Preflight.exe preflight\Preflight.cpp /link /SUBSYSTEM:CONSOLE hid.lib cfgmgr32.lib setupapi.lib user32.lib advapi32.lib || goto fail
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /Foout\TouchDryRun.obj /Feout\TouchDryRun.exe dryrun\TouchDryRun.cpp /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib setupapi.lib hid.lib || goto fail
copy /y "preflight\Run-Preflight.cmd" "out\Run-Preflight.cmd" >nul || goto fail
if /I "%~1"=="diagnostics" goto done
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /Foout\DirectCheck.obj /Feout\DirectCheck.exe DirectCheck.cpp /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib setupapi.lib hid.lib shell32.lib || goto fail
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /Foout\GeometryCheck.obj /Feout\GeometryCheck.exe GeometryCheck.cpp /link /SUBSYSTEM:CONSOLE setupapi.lib hid.lib || goto fail
pushd controller || goto fail
rc /fo ..\out\KernelSwitch.res KernelSwitch.rc
if errorlevel 1 (
  popd
  goto fail
)
popd
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /MT /Foout\KernelSwitch.obj /Feout\TouchPTPPortable.exe controller\KernelSwitch.cpp out\KernelSwitch.res /link /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib wtsapi32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib comctl32.lib uuid.lib || goto fail
msbuild driver\TouchPTPPortable.vcxproj /t:Rebuild /p:Platform=x64 /p:Configuration=Release /p:SignMode=Off || goto fail
:done
popd
echo Build complete. No software was installed.
exit /b 0
:fail
popd
echo Build failed. Review the first error.
exit /b 1

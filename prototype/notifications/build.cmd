@echo off
rem Builds the notification probe and two packages of it in build\notifications: one that declares
rem the capability of the notification listener, and one that does not (its name ends in Bare).
rem They are signed with the development certificate that packaging\pack.cmd made.
setlocal
cd /d "%~dp0..\.."
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%V in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%V"
if not defined VSROOT ( echo MSVC x64 not found & exit /b 1 )
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "SDK="
for /d %%D in ("%ProgramFiles(x86)%\Windows Kits\10\bin\10.*") do if exist "%%D\x64\makeappx.exe" set "SDK=%%D\x64"
if not defined SDK ( echo Windows SDK not found ^(makeappx^) & exit /b 2 )

set "OUT=build\notifications"
if not exist %OUT% mkdir %OUT% || exit /b 3
for %%P in (Probe Bare) do if exist %OUT%\%%P rmdir /s /q %OUT%\%%P
cl /nologo /std:c++17 /await /utf-8 /EHsc /W4 /O1 /MT /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /Fo:%OUT%\ prototype\notifications\probe.cpp /Fe:%OUT%\probe.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED windowsapp.lib user32.lib shell32.lib shlwapi.lib advapi32.lib ole32.lib || exit /b 4

for %%P in (Probe Bare) do (
  mkdir %OUT%\%%P\assets
  copy /y packaging\assets\*.png %OUT%\%%P\assets\ >nul || exit /b 5
  copy /y %OUT%\probe.exe %OUT%\%%P\probe.exe >nul || exit /b 5
)
copy /y prototype\notifications\AppxManifest.xml %OUT%\Probe\ >nul || exit /b 5
powershell -NoProfile -Command "$t=(Get-Content -LiteralPath 'prototype\notifications\AppxManifest.xml' -Raw -Encoding UTF8) -replace '\s*<uap3:Capability[^>]*>','' -replace 'TileinStart\.Probe','TileinStart.Bare' -replace 'Notification probe','Bare notification probe'; [IO.File]::WriteAllText((Join-Path (Get-Location) '%OUT%\Bare\AppxManifest.xml'),$t)" || exit /b 5
for %%P in (Probe Bare) do (
  "%SDK%\makeappx.exe" pack /o /d %OUT%\%%P /p %OUT%\%%P.msix >nul || exit /b 6
  "%SDK%\signtool.exe" sign /fd SHA256 /n "Benco" %OUT%\%%P.msix || exit /b 7
)
echo OK - %OUT%

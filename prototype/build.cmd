@echo off
setlocal
cd /d "%~dp0.."
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 2
for /f "usebackq tokens=*" %%V in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%V"
if not defined VSROOT exit /b 3
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 4
set "N=%USERPROFILE%\.nuget\packages"
if defined NUGET_PACKAGES set "N=%NUGET_PACKAGES%"
set "F=%N%\microsoft.windowsappsdk.foundation\2.3.12"
set "T=out\WinUI"
set "OPT=/O1 /MT /Gy"
if /i "%~1"=="debug" (
  set "T=build\winui\debug"
  set "OPT=/Od /MTd /D_DEBUG /Zi /Fd:build\winui\debug\compile.pdb"
)
if not exist "%T%" mkdir "%T%"
if not exist build\winui\restore\project.assets.json (
  dotnet restore prototype\tools.csproj -p:BaseIntermediateOutputPath=..\build\winui\restore\ || exit /b 4
)
if not exist build\winui\include\winrt\Microsoft.UI.Xaml.Controls.h (
  "%N%\microsoft.windows.cppwinrt\2.0.250303.1\bin\cppwinrt.exe" -in sdk -in "%N%\microsoft.windowsappsdk.interactiveexperiences\2.1.9\metadata\10.0.18362.0" -in "%N%\microsoft.windowsappsdk.winui\2.3.9\metadata" -in "%N%\microsoft.windowsappsdk.foundation\2.3.12\metadata" -in "%N%\microsoft.web.webview2\1.0.3719.77\lib" -out build\winui\include || exit /b 5
)
cl /nologo /std:c++17 /await /utf-8 /EHsc /MP /W4 %OPT% /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /Ibuild\winui\include /I"%F%\include" /I"%N%\microsoft.windowsappsdk.interactiveexperiences\2.1.9\include" /I"%N%\microsoft.windowsappsdk.runtime\2.5.1\include" /Fo:build\winui\ prototype\main.cpp src\model.cpp /Fe:%T%\TileinStartWinUI.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OPT:REF /OPT:ICF windowsapp.lib user32.lib shell32.lib shlwapi.lib propsys.lib ole32.lib oleaut32.lib uuid.lib "%F%\lib\native\x64\Microsoft.WindowsAppRuntime.Bootstrap.lib" || exit /b 6
copy /y "%F%\runtimes\win-x64\native\Microsoft.WindowsAppRuntime.Bootstrap.dll" "%T%\" >nul || exit /b 7
copy /y "%F%\license.txt" "%T%\WindowsAppSDK-license.txt" >nul || exit /b 8
echo OK - %T%\TileinStartWinUI.exe

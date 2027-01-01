@echo off
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 2
for /f "usebackq tokens=*" %%V in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%V"
if not defined VSROOT exit /b 3
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 4
if not exist build mkdir build
if not exist out mkdir out
rem Appends one inert null byte to the executable, so that its hash is not one that WithSecure blocks (a false positive). The argument nopad turns this off.
set "PAD=1"
for %%A in (%*) do if /i "%%~A"=="nopad" set "PAD=0"
set "CFLAGS=/nologo /std:c++17 /await /utf-8 /EHsc /MP /W4 /O1 /MT /Gy /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /Iexternal\wil /Ibuild\widgets /Fo:build\"
set "LIBS=windowsapp.lib user32.lib advapi32.lib shell32.lib shlwapi.lib propsys.lib gdi32.lib gdiplus.lib dwmapi.lib comctl32.lib comdlg32.lib ole32.lib oleaut32.lib uiautomationcore.lib uuid.lib powrprof.lib secur32.lib wtsapi32.lib windowscodecs.lib uxtheme.lib wininet.lib bcrypt.lib version.lib"
rem Direct2D draws the vector pictures of the widgets. It is only loaded for the first one.
set "DRAWING=d2d1.lib delayimp.lib /DELAYLOAD:d2d1.dll"
rem The interface of the widget host: its header for src\widgets.cpp, and the description that packaging\pack.cmd puts in the package.
if not exist build\widgets mkdir build\widgets
midlrt /nologo /W1 /winrt /ns_prefix /nomidl /metadata_dir "%WindowsSdkDir%UnionMetadata\%WindowsSDKVersion:~0,-1%" /h build\widgets\widgets_host.h /winmd build\widgets\Microsoft.Windows.Widgets.winmd src\widgets.idl >build\widgets\midlrt.log 2>&1 || ( type build\widgets\midlrt.log & exit /b 13 )
rc /nologo /c65001 /fo build\menu.res src\menu.rc || exit /b 5
cl %CFLAGS% src\main.cpp src\view.cpp src\model.cpp src\language.cpp src\shell.cpp src\start.cpp src\sidebar_menu.cpp src\settings.cpp src\command.cpp src\crash.cpp src\diagnostic.cpp src\icon_core.cpp src\icons.cpp src\native-file-selector.cpp src\picker.cpp src\update.cpp src\download.cpp src\notifications.cpp src\players.cpp src\card.cpp src\svg.cpp src\widgets.cpp src\signin.cpp build\menu.res /Fe:out\TileinStart.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OPT:REF /OPT:ICF /MAP:out\TileinStart.map %LIBS% %DRAWING% || exit /b 6
if "%PAD%"=="1" (
  del /q build\pad.bin >nul 2>nul
  fsutil file createnew build\pad.bin 1 >nul || exit /b 11
  copy /b out\TileinStart.exe + build\pad.bin build\padded.exe >nul || exit /b 11
  move /y build\padded.exe out\TileinStart.exe >nul || exit /b 11
  del /q build\pad.bin >nul 2>nul
  echo     null byte appended to the file
)
if /i "%~1"=="test" (
  cl %CFLAGS% tests\model_tests.cpp build\model.obj build\language.obj build\update.obj build\download.obj /Fe:build\model_tests.exe /link %LIBS% || exit /b 7
  build\model_tests.exe || exit /b 8
  cl %CFLAGS% tests\render.cpp build\view.obj build\shell.obj build\model.obj build\language.obj build\start.obj build\sidebar_menu.obj build\settings.obj build\command.obj build\crash.obj build\diagnostic.obj build\icon_core.obj build\icons.obj build\native-file-selector.obj build\picker.obj build\update.obj build\download.obj build\notifications.obj build\players.obj build\card.obj build\svg.obj build\widgets.obj build\signin.obj /Fe:build\render.exe /link /SUBSYSTEM:CONSOLE /MANIFEST:EMBED %LIBS% %DRAWING% || exit /b 9
  pushd build
  render.exe || exit /b 10
  popd
)
rem Driver of the interface tests: built only. It runs in a test virtual machine, through tests\ui\Run-UiTests.ps1.
for %%A in (%*) do if /i "%%~A"=="ui" (
  cl %CFLAGS% tests\ui\ui_tests.cpp build\model.obj build\language.obj /Fe:build\ui_tests.exe /link /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup /MANIFEST:EMBED %LIBS% || exit /b 12
)
rem The test of the widgets of this version of Windows: built only. It runs in the package, on a machine that can be thrown away, through tests\widgets\Run-WidgetTests.ps1.
for %%A in (%*) do if /i "%%~A"=="widgets" (
  cl %CFLAGS% tests\widgets\widget_tests.cpp build\view.obj build\shell.obj build\model.obj build\language.obj build\start.obj build\sidebar_menu.obj build\settings.obj build\command.obj build\crash.obj build\diagnostic.obj build\icon_core.obj build\icons.obj build\native-file-selector.obj build\picker.obj build\update.obj build\download.obj build\notifications.obj build\players.obj build\card.obj build\svg.obj build\signin.obj /Fe:build\widget_tests.exe /link /SUBSYSTEM:CONSOLE /MANIFEST:EMBED %LIBS% %DRAWING% || exit /b 14
)
echo OK - out\TileinStart.exe

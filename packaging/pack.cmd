@echo off
rem Builds and signs the MSIX package from out\TileinStart.exe, then the setup program that carries it.
rem The file is named after the version and the architecture of the manifest: out\TileinStart_1.2.3.4_x64.msix.
rem The certificate is self-signed, CN=Benco, and created in the store of the user when it is missing: a machine installs the package only once it trusts that certificate.
setlocal
cd /d "%~dp0.."

if not exist "out\TileinStart.exe" ( echo out\TileinStart.exe is missing - run build.cmd first & exit /b 1 )

set "SDK="
for /d %%D in ("%ProgramFiles(x86)%\Windows Kits\10\bin\10.*") do if exist "%%D\x64\makeappx.exe" set "SDK=%%D\x64"
if not defined SDK ( echo Windows SDK not found ^(makeappx^) & exit /b 2 )

set "VERSION="
set "ARCH="
for /f "usebackq tokens=1,2" %%A in (`powershell -NoProfile -Command "$i=([xml](Get-Content -LiteralPath 'packaging\AppxManifest.xml' -Raw -Encoding UTF8)).Package.Identity; '{0} {1}' -f $i.Version,$i.ProcessorArchitecture"`) do ( set "VERSION=%%A" & set "ARCH=%%B" )
if not defined ARCH ( echo Version or architecture not found in packaging\AppxManifest.xml & exit /b 2 )
set "PACKAGE=out\TileinStart_%VERSION%_%ARCH%.msix"

rem Staging of the content of the package
if exist build\msix rmdir /s /q build\msix
mkdir build\msix\assets
copy /y packaging\AppxManifest.xml build\msix\AppxManifest.xml >nul || exit /b 3
copy /y packaging\assets\*.png build\msix\assets\ >nul || exit /b 3
copy /y out\TileinStart.exe build\msix\TileinStart.exe >nul || exit /b 3
rem The same file again, which Windows starts at sign-in: see src\signin.cpp.
mkdir build\msix\signin
copy /y out\TileinStart.exe build\msix\signin\TileinStart.exe >nul || exit /b 3
rem The interface of the widget host, which the manifest names: see src\widgets.idl.
copy /y build\widgets\Microsoft.Windows.Widgets.winmd build\msix\ >nul || exit /b 3
copy /y LICENSE build\msix\LICENSE.txt >nul || exit /b 3
copy /y external\wil\LICENSE build\msix\WIL-LICENSE.txt >nul || exit /b 3
copy /y external\wil\ThirdPartyNotices.txt build\msix\WIL-THIRD-PARTY-NOTICES.txt >nul || exit /b 3

rem The packages of other versions stay in out: tests\ui\Run-PackageTest.ps1 tests the update from the latest of them.
"%SDK%\makeappx.exe" pack /o /d build\msix /p "%PACKAGE%" || exit /b 4

rem Development certificate: created when it is missing, then its public key is exported for the machines that are to trust it
powershell -NoProfile -ExecutionPolicy Bypass -Command "$s='CN=Benco'; $c=Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object {$_.Subject -eq $s} | Select-Object -First 1; if (-not $c){ $c=New-SelfSignedCertificate -Type CodeSigningCert -Subject $s -CertStoreLocation Cert:\CurrentUser\My -KeyUsage DigitalSignature -KeyExportPolicy Exportable -NotAfter (Get-Date).AddYears(5) -FriendlyName 'Tile in Start dev' }; Export-Certificate -Cert $c -FilePath 'out\TileinStart-devcert.cer' -Force | Out-Null; Write-Host ('Certificate: '+$c.Thumbprint)" || exit /b 5

"%SDK%\signtool.exe" sign /fd SHA256 /n "Benco" "%PACKAGE%" || exit /b 6

echo OK - %PACKAGE%

rem What the application reads to know that a version is out: see src\update.h. Written once the package is signed, for it holds its hash.
powershell -NoProfile -ExecutionPolicy Bypass -Command "$p=Get-Item -LiteralPath '%PACKAGE%'; $v=[version]'%VERSION%'; $h=(Get-FileHash -LiteralPath $p.FullName -Algorithm SHA256).Hash.ToLowerInvariant(); [IO.File]::WriteAllText((Join-Path (Get-Location) 'out\TileinStart-update.txt'),('TSUP',$v.ToString(3),$h,$p.Length,'' -join [char]10),[Text.Encoding]::ASCII)" || exit /b 9

rem Setup program: it carries the package and its certificate, has the certificate trusted, then installs the package.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" ( echo Visual Studio not found ^(vswhere^) & exit /b 7 )
for /f "usebackq tokens=*" %%V in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%V"
if not defined VSROOT ( echo MSVC x64 not found & exit /b 7 )
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 7
if exist build\setup rmdir /s /q build\setup
mkdir build\setup
copy /y "%PACKAGE%" build\setup\package.msix >nul || exit /b 7
copy /y out\TileinStart-devcert.cer build\setup\certificate.cer >nul || exit /b 7
set "SETUP=out\TileinStart_%VERSION%_%ARCH%_setup.exe"
rc /nologo /c65001 /d VERSION_NUMBERS=%VERSION:.=,% /d VERSION_TEXT=%VERSION% /fo build\setup\setup.res packaging\setup.rc || exit /b 8
cl /nologo /std:c++17 /await /utf-8 /EHsc /W4 /O1 /MT /Gy /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DPACKAGE_VERSION=%VERSION% /Fo:build\setup\ packaging\setup.cpp build\setup\setup.res /Fe:%SETUP% /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTUAC:level='asInvoker' uiAccess='false'" windowsapp.lib crypt32.lib user32.lib shell32.lib ole32.lib advapi32.lib gdi32.lib comctl32.lib || exit /b 9
echo OK - %SETUP%
endlocal

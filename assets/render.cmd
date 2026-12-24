@echo off
setlocal
cd /d "%~dp0"
set "PATH=%PATH%;%ProgramFiles%\Inkscape\bin"
inkscape.com --export-width=1024 --export-filename=TileinStart.png TileinStart.svg || exit /b 1
magick TileinStart.png -alpha on -define icon:auto-resize=256,128,96,64,48,40,32,24,20,16 TileinStart.ico || exit /b 2

# Tile in Start · WinUI 3 prototype

This variant tests the gestures and the rendering of the grid on a Windows 11 x64 desktop. It opens its own window and leaves the Start button and the Windows key to their current owner. It installs no service and no shortcut.

## Usage

From the root of the project, run under cmd

```bat
prototype\build.cmd
out\WinUI\TileinStartWinUI.exe
```

Under Git Bash, use `./prototype/build.cmd`. On another machine, copy the whole `out\WinUI` folder. Keep the bootstrap DLL next to the program. The [Windows App Runtime x64 of the 2.x branch](https://learn.microsoft.com/en-us/windows/apps/windows-app-sdk/downloads) must be present, in version 2.5.1 or a later compatible one.

- Drag a tile to the left or right half of another one to insert it before or after. A vertical bar shows the position. A drop on the heading of the destination group adds the tile at the end.
- Grab the heading, by the name or by the handle, to move the whole group. The horizontal bar shows the position between the groups. The free area under the last group lets you put it at the end of the column.
- Release outside a target or press Esc during the gesture to cancel. At rest, Esc, the cross and Alt+F4 close the prototype.
- The first change saves the demonstration set to `%LOCALAPPDATA%\TileinStart-WinUI\layout.json`. Start again to take the layout back. The main application keeps its own profile.

The demonstration has six groups, thirty tiles of the same size and three tiles per row. The `style.columns` field of the demonstration file accepts 3, 4 or 5. A group stays attached to its heading. The common format records where columns start, so a column left entirely empty is packed when the prototype opens again.

## Scope

The prototype reuses the C++ layout of Tile in Start. The apps are illustrative. The demonstration symbols serve to test the display. Search, launching, synchronization with the Windows pins, customization through a dialog and the interceptions of Start stay outside this experiment. The number of group columns is fixed at three. Horizontal and vertical scrolling are shared, without automatic scrolling during a gesture.

## Architecture

A Win32 window takes the work area. It hosts a [WinUI 3 XAML island](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/host-controls-existing-desktop-apps). A horizontal container sets three vertical ListViews side by side. Each item holds its heading and a GridView. Each row of tiles measures 128 DPI-independent units, four of them for spacing. The heights of the groups follow their contents. A single ScrollViewer wraps the whole.

The WinUI pointer capture on the face of the tile or on the heading decides what is carried. The code computes the destination in the coordinates of the controls. It changes only the collections concerned, on release. WinUI lays out the neighbors and animates them. The prototype does not use the system drag-and-drop between windows.

The build needs the Visual Studio 2022 Build Tools with MSVC x64, C++17 and a Windows 10 SDK, and the .NET SDK: the first run restores the NuGet packages with it, then generates the C++/WinRT projections. Later builds reuse the cache. The application runs as native C++. `prototype\build.cmd debug` produces the development binary separately.

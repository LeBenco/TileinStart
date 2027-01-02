<p align="center">
    <img height="200" alt="Tile in Start" src="assets/TileinStart.svg" />
</p>

# Tile in Start

Tile in Start brings the tiled Start menu of Windows 10 to Windows 11. Arrange apps in groups and folders, customize each tile and choose your own menu background.

Tile customization was inspired by TileIconifier. Many thanks to its author for years of good and loyal service!

## Install

Tile in Start runs on x64 editions of Windows 10 (version 1809 or later) and Windows 11.

Open the [latest release](https://github.com/LeBenco/TileinStart/releases/latest). Under **Assets**, download and run the file ending in `_x64_setup.exe`.

Setup includes Tile in Start’s own self-signed certificate. See the [technical note on installation and trust](TECHNICAL.md#installation-and-trust).

## Usage

Tiles, groups and folders work much like those of the Windows 10 Start menu. Here is what differs or is less obvious.

### Switch menus

Setup asks whether the Start button and the Windows key should open your tiles for this session only or at every sign-in. Updates keep your choice.

To change it later, launch Tile in Start, or click the sliders above the gear in the menu:

- **Turn on Tile in Start** also starts it at every sign-in.
- **Use the Windows menu** also turns off automatic startup. Close the settings to quit.

Both take effect immediately, even if you click **Cancel**.

### Arrange your tiles

Tile in Start imports your Windows pins on first use, including groups and folders on Windows 10. After that, your changes leave the Windows menu as it is. Apps that you newly pin in Windows appear in a group called **New**.

Placement is freer than in Windows 10. Groups move sideways one tile at a time, and you can leave gaps between groups and within a group. Drag a tile into open space to create a group.

**The settings of a tile override those of the menu.** For example, you can hide labels across the menu and show them only on selected tiles. Right-click a tile and choose **Customize…**.

To resize the menu by its edges, first clear **Full screen menu** in the **Layout** settings.

### Picture of a tile

Under **Customize…**, double-click the preview to pick a picture or icon. Keep the source file in place: Tile in Start only remembers its path.

### Live tiles

Tiles can show the notifications of their app, or what a music or video player is playing. Both are off by default. Turn them on in the **Live tiles** settings. They are read on your PC, and neither stored nor sent.

On Windows 11, right-click an empty place in the menu to add a widget, such as the weather. Its tile shows an icon that opens the widget, or the widget itself, as set under **Customize…**. Microsoft does not document how other programs can show widgets, so [a Windows update may break them](TECHNICAL.md#windows-11-widgets).

### Language

Tile in Start is available in English and French, and follows the Windows language. You can [add a translation](TECHNICAL.md#translations).

### Updates

Weekly checks for a new version are off by default. Turn them on under **About**.

## Build

See [Build and test](TECHNICAL.md#build-and-test) in the technical note.

## License

Tile in Start is distributed under the [GNU GPL version 3](LICENSE). The icon picker comes from [IconicFolders](https://github.com/LeBenco/IconicFolders), by the same author and under the same license. The [WIL](https://github.com/microsoft/wil) header library from Microsoft is included in `external/wil` under the MIT license, with its notices.

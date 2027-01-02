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

Tile in Start works like the Start menu of Windows 10. Only what differs is described here.

### Switch menus

Launch Tile in Start, or click the sliders above the gear in the menu, to open its settings. **Turn on Tile in Start** also starts it at every sign-in. **Use the Windows menu** brings the Windows menu back and turns off automatic startup.

### Arrange your tiles

Your Windows pins are imported on first use. What you change afterwards leaves the Windows menu as it is.

Placement is freer than in Windows 10: groups move sideways one tile at a time, and you can leave gaps between and within them.

**The settings of a tile override those of the menu.** For example, hide all labels, then show them on a few tiles with **Customize…**.

### Picture of a tile

Under **Customize…**, double-click the preview to pick a picture. Keep the file in place: Tile in Start only remembers its path.

### Live tiles

Tiles can show notifications and what is playing. Turn this on in the **Live tiles** settings.

On Windows 11, right-click an empty place in the menu to add a widget, such as the weather. [A Windows update may break widgets](TECHNICAL.md#windows-11-widgets).

### Language

Tile in Start follows the Windows language, in English or French. You can [add a translation](TECHNICAL.md#translations).

## Build

See [Build and test](TECHNICAL.md#build-and-test) in the technical note.

## License

Tile in Start is distributed under the [GNU GPL version 3](LICENSE). The icon picker comes from [IconicFolders](https://github.com/LeBenco/IconicFolders), by the same author and under the same license. The [WIL](https://github.com/microsoft/wil) header library from Microsoft is included in `external/wil` under the MIT license, with its notices.

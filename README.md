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

### Switch menus

Setup asks when to use the Start button and the Windows key for your tiles. **For this session only** stops when you sign out. With **Now and every time I sign in**, Tile in Start also starts silently when you sign in. Updates keep your choice.

If Tile in Start is off, launch it to open its settings, then choose **Turn on Tile in Start**. It will then start at every sign-in.

To switch back, click the sliders above the gear or launch Tile in Start again. Choose **Use the Windows menu**, then close the settings to quit. This also turns off automatic startup. Switching menus takes effect immediately, even if you click **Cancel**.

### Arrange your tiles

Tile in Start imports your Windows pins on first use, including groups and folders on Windows 10. Newly pinned Windows apps appear in **New**. Pinning or removing a tile in Tile in Start leaves the Windows menu unchanged.

Placement is more flexible than in Windows 10. Drag a group by its heading to move it sideways one tile at a time. You can leave gaps between groups and within a group. To create a group, drag a tile into open space until **New group** appears. Click a heading to rename its group. Clear the name to show none: the empty space above the tiles still works as a heading.

**Individual tile settings override the menu defaults.** For example, you can hide labels across the menu and show them only on selected tiles. The same goes for notifications and for what is playing. Right-click a tile and choose **Customize…**. A box that is neither checked nor empty follows the menu.

### Size of the menu

The menu fills the screen at first. Under **Layout**, clear **Full screen menu** to make it smaller, then drag its edges or corners. It can become as large as the screen or shrink to a corner of it. Its tiles keep their size and its groups move to use the width. On Windows 11, it has the rounded corners of the other windows.

The menu stands above the taskbar and lines up with the Start button, like that of Windows 10. **Horizontal position** and **Vertical position** place it elsewhere. The edges that hold it in place do not move. A centered menu grows on both sides at once. If Windows does not tell where the Start button is, the menu goes to the left.

### Picture of a tile

Right-click a tile, choose **Customize…** and double-click the preview to pick a picture or icon. Keep the source file in place. Tile in Start remembers its path.

### Notifications

Tiles can show the notifications that their apps have left in the notification center of Windows. This is off by default. Under **Live tiles → Notifications**, choose **Count** for their number, or **Count and messages** to also read the last one on tiles at least two places wide. Point to a tile to read the last three. A folder adds up those of its tiles.

Right-click a tile and choose **Clear notifications** to remove them, from the notification center too.

Notifications are read on your PC each time the menu opens. They are neither stored nor sent.

### What is playing

The tile of a music or video player can show what it plays: the cover, and on tiles at least two places wide the title, the artist and two buttons to pause or go to the next track. The menu stays open when you use them. This is off by default. Under **Live tiles**, check **Show what is playing**. Point to a smaller tile to read the title.

It works with any player that Windows shows in its own media controls. What is playing is read on your PC while the menu is open. It is neither stored nor sent. On Windows 10, a player that starts while the menu is already open appears the next time you open it.

### Widgets

On Windows 11, the menu can show widgets: weather, stocks, sports and others that your apps offer. Right-click an empty place in the menu, choose **Add a widget** and pick one. It becomes a tile where you clicked. A check mark shows the ones you already have. **Find more widgets…**, at the end of the list, opens the Microsoft Store page of the apps that offer some.

A widget has two modes. To switch between them, right-click its tile and choose **Customize…**:

- **Icon**, the default: the tile shows the icon of the widget, and a longer tile also shows its main information. The weather icon follows the current weather, with the temperature beside it, and a large weather tile ends with the next days. Click the tile to close the menu and open the widget in its own window. **Size when opened** selects how much it shows, among the sizes that the widget offers: small, medium or large. That window closes when you click elsewhere or press Escape.
- **Full widget**: the tile shows the widget itself. It takes at least two places across. A larger tile shows the widget larger, or shows more of it, depending on its shape.

In both modes, click the widget to open the page it links to.

Move a widget like any other tile. It cannot go in a folder. **Customize…** also sets its size and background, and the icon grows with the tile.

Widgets need the installed version of Tile in Start and the Windows widget service. Otherwise **Add a widget** does not appear, and the **Live tiles** settings say why. Buttons and fields in a widget are left out. Each widget decides when its own data changes. Until its data arrives, a widget shows only its icon or its name.

Microsoft does not document how other programs can show widgets, so a Windows update may break this feature. Widgets get their data from their own apps. Tile in Start only downloads the pictures they refer to, while the menu or a widget is open.

### Language

Tile in Start follows the Windows language and falls back to English. Choose English or French under **General → Language**. You can also [add a translation](TECHNICAL.md#translations).

### Updates

Open **About** in settings to check for updates and install a new version. Weekly checks are optional and off by default.

## Build

See [Build and test](TECHNICAL.md#build-and-test) in the technical note.

## License

Tile in Start is distributed under the [GNU GPL version 3](LICENSE). The icon picker comes from [IconicFolders](https://github.com/LeBenco/IconicFolders), by the same author and under the same license. The [WIL](https://github.com/microsoft/wil) header library from Microsoft is included in `external/wil` under the MIT license, with its notices.

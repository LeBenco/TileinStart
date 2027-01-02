# Changelog

## 1.3.0

- A tile can show the notifications of its app, or what a music or video player is playing, with buttons to pause and skip. Both are off by default. Turn them on in the new **Live tiles** settings, or for a single tile.
- On Windows 11, the menu can show widgets, such as the weather. Right-click an empty place in the menu to add one. Its tile shows an icon that opens the widget, or the widget itself.
- The menu can take less than the full screen. Clear **Full screen menu** in the **Layout** settings, then drag its edges and choose where it stands.
- A group can go without a title: clear its name.
- Setup now has a window. It asks when to use Tile in Start, and shows its progress and any error.
- Saving the menu no longer fails when another program, such as an antivirus or a backup, briefly reads the layout file.

## 1.2.1

- Tile in Start now reads Windows pins in a single background export while it loads the app list. This speeds up the first import and subsequent refreshes.
- Search and **All apps** now include desktop apps registered for your account or for all users, even when they have no Start menu shortcut. For example, searching for either “FileSpacer” or “File Spacer” finds FileSpacer.
- Menu text now uses ClearType when it is enabled in Windows.

## 1.2.0

- A tile can span up to three places each way, in a group and in a folder: **Width** and **Height** in **Customize tile**. A larger tile allows a larger zoom of its icon.
- The import of the Windows 10 Start menu keeps the size of the tiles and of the folders.
- A new **About** tab gives the version, the license and the address of the project. It tells whether a newer version is out and installs it. A weekly check, off by default, announces new versions with a notification.
- Installed as a package, Tile in Start now starts at sign-in: Windows did not see the entry that the previous versions wrote. The choice made with them is kept. Tile in Start also appears among the startup apps of Windows.
- The Chocolatey package leaves no trusted certificate behind when its installation fails.

## 1.1.1

- The package installs from Windows 10 version 1809, Windows Server 2019 included. Before version 2004, Windows needs its **Sideload apps** setting turned on.

## 1.1.0

- First public version of Tile in Start, a Start menu in tiles for Windows 10 and Windows 11 (x64).
- Each tile can be customized: image, zoom and position, background colour and transparency, label.
- Tiles are gathered in named groups; groups and tiles are placed freely, folders included.
- Typing a few letters finds an application or a Windows setting; a typed folder or file path opens it.
- The background of the menu is the Windows wallpaper, a picture or a plain colour, sharp or blurred, and follows the wallpaper when it changes.
- The menu appears and disappears with a fade, a short slide from the taskbar, or both.
- Pinned applications are imported at the first launch, with the tiles and groups of the Windows 10 Start menu.
- The interface is in French and in English; a language is added with a `.po` file.
- A setup program carries the package: it has the certificate of the package trusted, with your agreement and administrator rights for that step only, then installs the package.

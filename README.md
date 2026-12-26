<p align="center">
    <img height="200" alt="Tile in Start" src="assets/TileinStart.svg" />
</p>

# Tile in Start

Tile in Start brings back to Windows 11 a supercharged version of the tile Start menu of Windows 10. Each tile can be customized the way TileIconifier allowed (many thanks to its author for all those years of good and loyal service!), and more:

- Customize each tile: size, picture, zoom and position, background color and transparency, label.
- Gather tiles into groups and name the groups.
- Place groups and tiles wherever you like, folders included.
- Type a few letters to find an app or a Windows setting.
- Choose the background of the menu: wallpaper, picture or solid color, sharp or blurred.

Tile in Start finds your pinned apps at its first launch.

Tile in Start also runs on Windows 10, if you want its advanced options. At its first launch, it takes over all the tiles and groups of your Start menu.

## Install on Windows 10 or 11 x64

Published versions are on the [Releases](https://github.com/LeBenco/TileinStart/releases) page. Each one provides the setup program, `TileinStart_<version>_x64_setup.exe`, and what it carries: the package `TileinStart_<version>_x64.msix` and its certificate `TileinStart-devcert.cer`.

**Read this first.** The package is signed with its author's own certificate, not with one issued by a recognized authority. Windows installs such a package only on a computer that trusts that certificate, and a computer that trusts it accepts any package signed with it. Install Tile in Start only if you trust this repository. All the sources are here and can be audited, and the published files are built from them by the [release workflow](.github/workflows/release.yml). The SHA-1 thumbprint of the certificate is `8506E69A9C96FD3C2FC9E99FDA620B98D0884E4A`.

**With the setup program.** Run it. It first looks whether the computer already trusts the certificate. If it does not, it shows the certificate and asks; when you accept, Windows asks for administrator rights, for that step only. It then installs the package for the current user, without administrator rights, closing Tile in Start if an earlier version is running, and starts it. A later version installs the same way, with no question.

**By hand.** Once per computer, in an administrator PowerShell, from the folder of the downloaded files:

```powershell
Import-Certificate -FilePath .\TileinStart-devcert.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople
```

Then, in an ordinary PowerShell, with Tile in Start closed:

```powershell
Add-AppxPackage -Path .\TileinStart_<version>_x64.msix
```

**Before Windows 10 version 2004.** Tile in Start needs Windows 10 version 1809 or later. Before version 2004, Windows installs a package that does not come from the Store only when **Sideload apps** is on: turn it on first, in Settings > Update & Security > For developers.

**Warnings from antivirus software.** These files are not signed by a recognized authority and few computers have seen them. Protections that judge a file by its reputation, such as SmartScreen or the "rare application" rules of some antivirus programs, may warn about them or block them. The setup program is the most exposed: it is an unknown program that asks for administrator rights. Tile in Start itself listens to the Windows key and to the click on the Start button ([how](#start-button)), which resembles what some unwanted programs do. Tile in Start does not use the network: it sends nothing and downloads nothing. If the setup program is blocked, install by hand: nothing is run but Windows itself.

**Remove.** Uninstall Tile in Start from the installed apps of Windows settings, or with `Get-AppxPackage Benco.TileinStart | Remove-AppxPackage`. To stop trusting the certificate, in an administrator PowerShell: `Remove-Item Cert:\LocalMachine\TrustedPeople\8506E69A9C96FD3C2FC9E99FDA620B98D0884E4A`. The layout stays in `%LOCALAPPDATA%\TileinStart`; delete that folder to remove it too.

**As a stand-alone program.** [Build](#build-and-run) `out\TileinStart.exe`, copy it to its final place, for example `%LOCALAPPDATA%\Programs\Tile in Start`, and run it. It needs no installer, no DLL, no certificate and no administrator rights. To update it, choose **Use the Windows menu**, close the settings, replace the file and turn Tile in Start on again.

The settings open at the first run. **Turn on Tile in Start** replaces the Windows menu at once. The layout is kept in `%LOCALAPPDATA%\TileinStart` across updates.

## Picture of a tile

In **Customize tile**, a double-click on the preview opens the icon picker taken from [IconicFolders](https://github.com/LeBenco/IconicFolders). It has three tabs: **Image or icon** (ICO, PNG, JPEG, BMP), **Another folder** (take the icon of a folder) and **Icon catalogue** (Windows collections, or an EXE or a DLL added to the list). It opens on the icon in place: that of the program, an icon taken from an EXE or a DLL, or a picture. Tile in Start keeps a reference to the chosen file and does not copy it. The size of the window, the last folder and the added sources are remembered in `HKCU\Software\TileinStart\IconPicker`.

## Updates

The **About** tab of the settings gives the version, the license and the address of the project. When it opens, it asks GitHub whether a newer version is out.

- Installed as a package, Tile in Start offers to install it. It downloads the package, compares it with the size and the SHA-256 published with the release, then hands it to Windows. Windows accepts it only when it carries the signature of the version already installed, closes Tile in Start, installs the new version and starts it again. No administrator rights are needed. The settings in progress are saved first.
- As a stand-alone program, it opens the page of the release.

**Look for a new version every week** does the same by itself and shows a notification when it finds one. It is off by default. It has no timer: the date of the last check is looked at when the menu opens.

These checks, and the download that you accept, are the only network accesses of Tile in Start. They send nothing but the request itself, which names the version in use.

## Language

Tile in Start is displayed in the language of Windows. To choose another one, open **Tile in Start settings**, select the **Language**, then **Save**. The change is immediate. English and French are provided. When Windows uses a language without a translation, Tile in Start is in English.

The texts of the program are in English. Translations are [gettext PO](https://www.gnu.org/software/gettext/manual/html_node/PO-Files.html) files in UTF-8, edited with a text editor or Poedit. `msgid` holds the English text, `msgstr` its translation.

- **Change the French texts**: copy [lang/fr.po](lang/fr.po) to `%LOCALAPPDATA%\TileinStart\lang` and edit the `msgstr` lines. This folder comes first and updates do not touch it. A `lang` folder next to the executable is read too.
- **Add a language**: copy the file under the code of the language, for example `de.po` or `pt-BR.po`. It appears in the list. A text without a translation stays in English.
- Quit Tile in Start and start it again to read the files. Entries marked `fuzzy` and files that are not in UTF-8 are ignored.

The executable holds a copy of the French translation, so it needs no `lang` folder. The names that Tile in Start gives to groups ("Pinned", "New", "New group") are translated when displayed and stay in English in `layout.json`. Names chosen by the user do not change. The commands that Windows adds to context menus, the buttons of message boxes and the file and color pickers keep the language of Windows.

In the code, every displayed text goes through `tr(L"…")`, or `N_(L"…")` when it is translated later. The tests fail when a text is missing from `lang/fr.po` or is no longer used.

## Build and run

From the root of the folder, run `build.cmd` under cmd, `.\build.cmd` under PowerShell or `./build.cmd` from Git Bash. It produces **out\TileinStart.exe**, a single executable to run in the normal interactive session.

- `TileinStart.exe` opens the settings, also when the program is already active. If the settings are already open, the same dialog comes back to the front.
- `TileinStart.exe --hidden` turns Tile in Start on at launch without showing the settings or the grid. It is the mode used at sign-in.
- `TileinStart.exe --about` opens the settings on their **About** tab. Windows uses it after an update, together with `--hidden` when Tile in Start was on.
- `TileinStart.exe --diagnostic` adds local measurements to `%LOCALAPPDATA%\TileinStart\timing.tsv`.
- When it stops on an unhandled error, Tile in Start writes `crash-<date>-<time>.log` in `%LOCALAPPDATA%\TileinStart`. The file gives the cause, the call stack as module+offset, the version and the last actions of the program. It stays on the computer, and only the ten most recent are kept. The offsets are read with `out\TileinStart.map`, produced by the same build: the `build` line of the log must match the `Timestamp` line of that file.
- `build.cmd test` builds again and runs the layout and rendering tests, which need no desktop. They check the animations of the menu, so the animations of Windows must be on. The test picture uses demonstration data.
- `build.cmd ui` also builds the driver of the interface tests, `build\ui_tests.exe`. Those tests take the mouse and the keyboard: they run in a Hyper-V test machine, with `powershell -ExecutionPolicy Bypass -File tests\ui\Run-UiTests.ps1 -VM <machine>`, and `-Case name,name` to run only a few. The launcher reaches the machine through PowerShell Direct, with credentials saved by `Export-Clixml` as `<CredentialRoot>\<machine>\guest-credential.xml`; the defaults of `-VM` and `-CredentialRoot` are those of the author's machines. It copies the program and the driver to the machine, runs them on its desktop, brings the results back to `build\ui\<machine>\` (journal, table, a screenshot at the instant of each failure, and the crash report of the menu if it stopped) and cleans up. Each scenario starts Tile in Start on a test profile of its own (`--lab`), asks it for the list of what it shows with the rectangles on the screen, acts as a user would (dragging a tile, typing, the wheel, a click on a button, text in a dialog), then checks the screen and the saved layout. Thirty scenarios cover the menu, its animations, its background and its blur, the search and typed paths, the settings, the tile editor, the icon picker, the groups, the list of apps and the startup. The machine must have a session open and unlocked.
- `packaging\pack.cmd` packages the application as a signed MSIX (see `packaging\AppxManifest.xml`), then builds the setup program that carries it ([packaging/setup.cpp](packaging/setup.cpp)). The files are named after the version and the architecture of the manifest, as MSIX packages usually are: `out\TileinStart_1.1.0.0_x64.msix` and `out\TileinStart_1.1.0.0_x64_setup.exe`. The certificate is self-signed, created when it is missing, and its public key is exported as `out\TileinStart-devcert.cer`. The packages of earlier versions stay in `out` under their own names.
- `powershell -ExecutionPolicy Bypass -File tests\ui\Run-PackageTest.ps1 -VM <machine>` checks that package and its setup program in a test machine (with `-SignIn` it also restarts the machine, which must sign its user in by itself, and checks that Windows starts Tile in Start, hidden and on): the setup program refuses to install while the certificate is not trusted and adds it when run with administrator rights; then installation of the previous package when there is one, update by the setup program over the running application, start from the Start menu entry, closing, removal, and a last installation by the setup program run as a user runs it. The question of the setup program and the prompt of Windows for administrator rights are not automated. The machine trusts the development certificate for the time of the test only. Results are in `build\package\<machine>\`.
- `assets\render.cmd` generates the PNG and the multi-resolution ICO again from [the SVG](assets/TileinStart.svg) with Inkscape and ImageMagick. These tools are needed only to change the icon.

The build needs the Visual Studio 2022 Build Tools with MSVC x64 and a Windows 10 or 11 SDK; it is checked with MSVC 14.44 and the SDK 10.0.19041.0, and on GitHub with the `windows-2022` image. `vswhere` finds the tools and `vcvars64` prepares the x64 build. The C++17 code uses Win32, GDI+, Shell COM, UI Automation and Windows.Data.Json. This choice gives direct access to the Explorer button and to Windows identifiers with a single small executable. The C++ runtime is linked statically. The `/await` option answers the requirements of the C++/WinRT headers of that SDK. No download, NuGet package or additional .NET runtime is required.

Two workflows run on GitHub. `tests.yml` builds the application and runs `build.cmd test`. `release.yml` runs on a version tag: it reuses those tests, checks that the tag, `src/version.rc` and the manifest carry the same version, signs the package, builds the setup program and publishes them with the notes of [CHANGELOG.md](CHANGELOG.md) and `TileinStart-update.txt`, the file that tells the installed versions about this one.

## Usage

A left click on Start or a press on the **Windows key alone**, left or right, opens or hides the grid. The keyboard action fires on release. Combinations such as Win+E and Win+R are left to Windows, as is the right click on Start. Esc hides the grid outside a move.

When an app started as administrator is in the foreground, Windows may open Start without passing the key to Tile in Start. The program then listens to the notification that Start opened. It checks the window and the system package in the foreground, closes Start with Esc and waits for the notification of its closing before showing the tiles. This pass through the Windows menu may be briefly visible. The mechanism also covers Ctrl+Esc when Windows opens Start. The search of Win+S stays independent. Tile in Start runs without elevation.

The menu appears and disappears with the animation chosen in the **Menu animation** list of the General tab of the settings: **Fade** (the default), **Slide** or **Fade and slide**. The slide is short: the menu comes from 40 points on the side of the taskbar, never covering it, and goes back there when it closes. Windows moves the picture of the menu that is already drawn; only the thin strip that comes back into view at each step is copied again. Another press during the transition reverses the movement from the point reached. When animations are off in Windows, the menu opens and closes at once, whatever this choice.

To change menus, open **Tile in Start settings** with the sliders above the gear, or start the program by hand. The button applies the change at once to the click and to the Windows key. The grid hides if it was visible and the settings stay open.

- **Turn on Tile in Start** also registers a hidden launch at the next sign-ins of the user. Installed as a package, Tile in Start then appears among the startup apps of Windows, in Settings > Apps > Startup. If you turn it off there, only that page can turn it on again. As a stand-alone program, keep the executable where it is.
- **Use the Windows menu** removes that automatic launch. If Windows is still selected when the settings close, Tile in Start quits completely.

The **Active menu** and **At sign-in** lines tell the current menu from the one planned for the next start of the session. **Save** and **Cancel** concern the appearance. The choice of the menu applies independently of those buttons. Alt+F4 has no effect in the grid and its settings windows. To quit Tile in Start, choose **Use the Windows menu** then close the settings. Nothing is added to the notification area, except while a new version is announced.

The **User** button, just above **Power**, opens its own menu. The name and the Windows identifier come first, read-only. **Manage my account** opens the **Your info** page of Windows settings. Then come **Lock**, **Switch user** and **Sign out**. Switching users leaves the apps open. In a Remote Desktop session this command is grayed out, so as not to cut the connection. Signing out asks Windows to close the session without forcing the apps to close.

Tile in Start offers the four actions even when locking is hidden in the display preferences of Start. The Windows policies that forbid these commands keep priority. Tile in Start changes none of these settings.

The **Power** button at the bottom left opens the power commands only, right above the button. Esc closes the active menu and leaves the tiles visible. Tile in Start forces the dark theme of the side and context menus. Context menus keep the native drawing of the Shell. If the theme functions are unavailable, they keep the colors of Windows. Extensions that draw their own entries may choose their colors. In high contrast, Windows does the drawing. The power captions come from the resources of Windows, and from the texts of Tile in Start when those are missing.

The list is computed again at each opening. The sleep modes depend on the hardware, on the power options of Control Panel and on the policies of the machine. A reduced hibernation file meant for fast startup is not enough to allow hibernation. This menu is limited to sleep, hibernation, shutdown and restart. Signing out stays available in the Win+X menu of Windows.

When Windows Update reports a pending restart, the update entries explicitly ask Windows to install the updates at shutdown or restart. An orange dot alone on "Restart" may also report a pending change of Windows components. The display may differ from that of the Start menu, depending on the policies and on the state of Windows Update. Tile in Start forces neither the closing of apps nor that of other sessions.

If the process stops abruptly, Windows takes the click and the Windows key back. If only the interface freezes, the program checks that it answers before intercepting the start of the click or the release of the Windows key alone. After 60 ms without an answer, it lets Windows handle the action. When the interface answers again, Tile in Start takes over. A gesture already intercepted at the time of the freeze may need a second try.

| Action | Command |
| --- | --- |
| Browse apps | Click ☰ at the top left. Click a folder to unfold or fold it. An initial or the A–Z button opens the index. |
| Search for an app | Start typing in the grid or in the list of apps. Use ↑ or ↓ then Enter, or click a result. |
| Add a tile | Type the name of the app or find it in ☰, then right-click and choose "Pin to Start". Move the new tile to the group you want. |
| Create a group | Drag a tile to a free space, outside the width of a group or more than one row under it, and release when the "New group" title appears. |
| Rename a group | Click its title or press F2 on the selected heading. Type the new name and confirm with Enter or a click elsewhere. Esc cancels. |
| Move a group | Grab its heading and drag it. The outlines of the tiles show the proposed position. Groups in the way move aside during the gesture. |
| Leave spaces | Move the group by steps of one tile in width. In height, a step is a group of one row, title and spacing included. The group also aligns on the top or the foot of neighboring groups, even in another column. The spaces left free are kept when the menu opens again. |
| Move a tile | Drag before or after a tile, or onto the title of the destination group to add it at the end of the group. The following tiles shift by one place. |
| Move a large tile | A tile of several places can be taken by any of them and lands by its top left one. Where all the places it needs are free, nothing else moves. Otherwise it is inserted there and the tiles that follow move on to the next places where they fit. In a folder, where no place stays empty, a row that gets too long passes its last tiles on to the next one. |
| Leave an empty place | Drag a tile onto a free place of its group: a light outline marks the place. The tile lands there, nothing else moves and the place it leaves stays empty. To close an empty place, drag onto it the tile that follows. |
| Create a folder | Drag a tile to the center of another one and release when a light frame surrounds it. At the center of a folder, the tile is added to it. Near the edges, the tile is inserted beside. |
| Open a folder | Click it. It appears centered on its icon, or shifted near an edge to stay whole on the screen. The menu stays visible through it. A click elsewhere or Esc closes it. |
| Reorder a folder | Open it, then drag a tile inside the frame. The neighbors move aside as in a group. Releasing between two rows, above the first or under the last creates a row. A row may stay incomplete and holds at most as many tiles as a group row. If it is full, its last tile goes to the next row. Esc cancels. |
| Group inside a folder | Releasing a tile in a free space of the frame creates a group, as in the menu. The frame grows during the drag. Dragging a title moves the whole group. Clicking it renames it. Releasing a tile on a title adds it at the end of the group. The original group may stay "Untitled". An empty group disappears. A single group without a name shows no title. |
| Take out of a folder | Drag a tile out of the frame to its place in the grid. A right click on the folder lets you move all the tiles out. A folder reduced to one tile becomes a plain tile again. |
| Customize | Right-click then "Customize", or F2 on the selected tile. The preview follows the label setting. A folder is customized the same way. A chosen picture replaces the miniatures of its contents; **Reset** brings them back. |
| Find the file | Right-click the tile then "Open file location". Windows may select the Start menu shortcut. When no file is associated with the tile and Windows does not offer this command, "Show in Applications" selects the app in File Explorer. |
| Remove | Right-click then "Remove tile", or Del. The group disappears with its last tile, also when unpinning from the list or the search. |
| Set up Tile in Start | Click the three sliders above the gear, or right-click the background then "Tile in Start settings…". |
| Open Windows settings | Click the gear at the bottom left. |
| Refresh | F5 or the circular arrow on the left. |
| Navigate | Tab, Shift+Tab or the arrows, Enter to open. The wheel and the paging keys to scroll. Shift+wheel, or the horizontal wheel, to scroll sideways. |

The tiles are all square and of the same size. The setting of **3, 4 or 5 tiles per row** fixes the maximum width of a group, 3 by default. A group of two tiles takes two cells, heading included. As soon as it reaches the limit, the following tiles go to the next row. Groups hold no subgroups.

The initial layout stacks the groups from top to bottom then goes to the next column. After a manual move, each group keeps its position independently of the others. If the screen shrinks, the groups that stick out are placed back in the visible area and the grid can scroll vertically.

The menu scrolls both ways. A group whose column goes past the right edge keeps its column: Shift+wheel, the horizontal wheel or the touchpad, the arrows and a drag near an edge lead to it, and a bar at the bottom shows the position. During a drag, one more column is available to drop a group there. With nothing to scroll downwards, the wheel alone scrolls sideways. The **Layout** tab of the settings lets you turn each direction off. Without **Horizontal scrolling**, the columns that stick out are stacked under the last visible column. Without **Vertical scrolling**, a full column continues in the next one. When what remains still does not fit, the tiles shrink, then the groups fill the columns one after the other, so that everything is on the screen.

The grid keeps room for **four columns of groups** when the available width allows it. With three tiles per row and a 1920 × 1080 screen, it can do so at the Windows scales of 100 %, 125 % and 150 %. If needed, it shrinks the tiles uniformly. If the four columns require tiles of less than 76 logical pixels, it shows fewer columns. Existing groups keep their tiles.

On a tile, the right click, the Menu key or Shift+F10 gives access to "Customize", "Remove tile" and the commands that Windows provides for that app. Depending on the app, you can for example open it, show the location of its file or run it as administrator. The commands that pin to the native Start menu stay filtered out.

A left click on the background keeps the menu open. Group titles are edited in place and have no context menu. An empty name or one already taken is reported in the heading. If you leave the field with an invalid name, the group keeps its former name.

A group keeps for its tiles its whole width (the number of tiles per row chosen in the settings), on its rows and one row below, as long as no other group is there. A tile dropped in that area joins the group at that place and leaves empty places behind it. A row left entirely empty takes no room, nor do the empty places after the last tile. Removing a tile, inserting it between two others or making a folder of it closes up the following ones as before, without touching the empty places already set. The inside of folders knows no empty places. Another group always goes to the right of a narrow group when pulled by its title. If the drop creates a group, it gets a unique name ("New group", "New group 2", and so on). Moving or removing the last tile deletes the original group automatically.

The grabbed tile stays highlighted during the move. When a group is grabbed, the title and all its tiles follow the mouse together. The grid takes the neighbors into account over the whole height of the group. A group can be aligned on an existing column or placed right after a narrower group. If the place is taken, the neighbors slide to the right, one after the other. A group that has no room left to shift right goes down under the obstacle. The other groups stay where they are.

The top or bottom edge scrolls the grid. Release on the destination to save. Esc during the gesture cancels the preview and leaves the menu open.

The default background takes the Windows wallpaper, cropped and darkened. A local picture or a solid color can replace it. The background follows its picture: when the Windows wallpaper changes, whatever program changes it, or when the chosen picture is replaced on the disk, the menu reads it again. Windows tells it as soon as the desktop settings change, and it checks the file at each opening, without polling in between. A background animated by a program that draws its own window behind the icons is not a Windows wallpaper: the menu then keeps the last still background that Windows knows. The tint, its strength, the background of the tiles, their transparency, the zoom and the visibility of labels are set globally. Each tile accepts its own settings of background, text, visibility, picture, zoom and position. The zoom changes the picture inside the tile. Custom pictures are referenced by path, so they must be kept on the disk.

In **Tile in Start settings** and **Customize**, the menu shows the changes while you make them. Moving the window lets you uncover the tiles. **Save** keeps the settings. **Cancel**, Esc or closing the window restores the previous state. The settings of a tile keep priority over the general values.

The general settings dialog has five tabs: **General** (language, menu animation, active menu), **Layout** (tiles per row, labels, scrolling), **Tiles** (color, transparency, declared backgrounds, zoom, trimming), **Background** (menu background, tint, blur, open folders) and **About** (version, license, [updates](#updates)). The two colors can be typed in hexadecimal, chosen in the Windows palette or picked on the screen with the color picker. In **Menu background**, choose the Windows wallpaper, a solid color or a picture. The **Tint strength** acts on the wallpaper and on pictures. The **Background image blur** slider blurs them, from 0 % (sharp picture) to 100 %; it does not apply to a solid color. The blur shows behind the dialog while you set it. It is computed once, when the picture or the setting changes, on a reduced copy of the picture: displaying the menu costs no more than with a sharp picture.

**Open folders background** and **Open folders transparency** apply to all folders. Without a setting, an open folder takes the tint of the menu and its strength. In **Customize**, a folder can have its own background, which has priority over the general setting. **Default** goes back to the previous level. A folder opens during the change to show the result.

To customize a single tile, use the following commands.

- Double-click the preview to change the picture, with the [icon picker](#picture-of-a-tile).
- The label options are under the settings and the preview. The field goes from one to three lines depending on the text, and Enter types a line break. Tiles show up to three lines, with an ellipsis if needed. The whole text is kept.
- **Width** and **Height** set how many places the tile spans, from 1 to 3 each way, starting from its own place. The menu shows the new size at once, and the tiles that follow move on to the next places where they fit. The same goes for a tile inside a folder, in the group it has there.
- The slider under the preview sets the zoom from 20 to 100 %, where the picture spans a tile of one place; a folder that shows its contents goes up to 138 %. A tile of several places may zoom further, up to that value times the smaller of its width and height, where the picture spans its smaller side. When the tile gets smaller, a zoom that its new size no longer allows comes down to the highest one it allows. The two position sliders adapt to the zoom and to the proportions of the picture to keep it entirely in the frame.
- On the left of the preview, type a code such as `#0078D7`, click the current color to open the Windows palette, or choose the color picker then click a pixel on the screen. Esc or a right click cancels the picking. Changing the color keeps the current transparency. If it came from the general settings, its value is copied to the custom background of the tile. The **Transparency** slider sets the background from 0 % (opaque) to 100 % (invisible).
- A Store app keeps by default the background that its publisher declares, even when the tile follows the general color. **Replace the declared background** applies the general color and transparency of tiles instead. The box has three states: checked, unchecked, or intermediate to follow the general setting **Replace declared backgrounds**. It is grayed out when the app declares no background. A color chosen for the tile keeps priority.
- **Reset**, on the right of the file name, restores the icon of the app. The **Default** buttons of the zoom and of the color restore the matching settings. **Restore general settings** also puts back the name of the app, the display of the label, the centered position and the size of one place. The tile keeps its place in its group.

In **Tile in Start settings**, choose "Always" or "Never" for the labels. Each tile follows the **General setting** by default. To make an exception, choose "Always" or "Never" in **Customize**. Hovering, keyboard selection and moving do not change the visibility of the text. Labels are hidden by default.

When the label is hidden or empty, leave the pointer on the tile to read the name of the app in a tooltip. Even if the tile was renamed, the tooltip uses the name given by Windows. Tiles whose label is visible show no tooltip.

## All apps and search

The **☰** panel gathers the shortcuts of the two Start menus, personal and common. Folders of the same name are merged at each level. Apps without a shortcut are listed at the root. Click a letter in the index to reach the matching section. The right and left arrows open a folder, fold it or go up to its parent. To come back to the tiles, click ☰ or the background on the right of the panel. The blue mark appears on ☰ only while the panel is open.

From the first character, the menu also searches among the apps without a tile. While a group is being renamed, typing stays in the title. Accents may be left out and words inverted. For example, on a French Windows, `parametres` finds *Paramètres* and `notes bloc` finds *Bloc-notes*. The ranking favors the full name, then the start of the name. From three characters, a word may also match the Windows identifier.

The search also recognizes a command, as the Run box of Windows does, and offers it after the apps with the mention "Command": the address of a registered protocol (`ms-settings:`, `ms-settings:display`, `shell:startup`), a program of the system folders or of the path (`cmd`, `notepad`, `devmgmt.msc`), a program registered by its name (`excel`), with its arguments, or the path of a folder or a file (`%windir%`, `C:\Program Files`, `D:\Notes\list.txt`, `\\server\share`). Enter runs it in the folder of the user. A path opens the way Windows opens it: a folder in the default file manager, a file in the program associated with its type. A program keeps its icon, with a small prompt on the corner when it opens a terminal rather than a window. A `.bat` or `.cmd` script shows the prompt alone; an address, a folder or a file shows an opening sign. A path of this computer is offered only if it exists. A network path, `\\server\share` or a network drive, is offered as typed: nothing is asked of the network while typing, and Windows reports a missing location when it is validated. A program on the network does not show its icon.

From three characters, the search also offers Windows settings, after the apps and with the mention "Setting": pages of the Settings app and tasks of Control Panel. For example, `uninstall` leads to *Add or remove programs*. Tile in Start reads for this the catalogue that Windows provides to its own search (`%SystemRoot%\ImmersiveControlPanel\Settings\AllSystemSettings_*.xml`): names and keywords are therefore those of the system, in its language and in English. A word of the name or of a keyword must start with the typed text. General pages come before their detailed settings, and the list stops at the 24 best results. Enter opens the page and, when possible, the targeted setting in that page. Entries whose display condition Tile in Start cannot evaluate, and those of Windows Security, are not offered. A setting has no context menu and cannot be pinned.

- The ↑ and ↓ arrows, Tab, Shift+Tab and the paging keys move the selection. The wheel scrolls the results.
- Enter starts the selected app. The right click or the Menu key opens the same context menu in the list and in the search results.
- **Pin to Start** adds a tile to *New*. If the tile exists, **Unpin from Start** removes it and **Customize tile…** opens its editor.
- These commands act on Tile in Start only. The menu takes the captions of Windows in the language of the system when they are available, and its own otherwise. To change the Windows pins, use the native menu or File Explorer.
- Erasing all the text, clicking × or the background brings back the previous view. Esc hides the menu.

The catalogue of the session comes from `shell:AppsFolder` and from the `.lnk` shortcuts of the Programs folders of the personal and common Start menus. It is refreshed in the background at each opening and with F5. To reference a portable executable, put a shortcut in the Programs folder of the Windows account, then refresh the catalogue. Searching and starting do not change the pins.

## Pins and saved layout

For each app of the `shell:AppsFolder` catalogue, Tile in Start asks the Shell for the [language-independent command names](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-icontextmenu-getcommandstring), without running those commands. `UnpinFromStartScreen` tells a pin that is present and `PinToStartScreen` a confirmed absence. No other program is started and the Windows layout is never changed. Taskbar pins are ignored.

- On Windows 10, when the menu is empty, the first import takes the layout of the Windows Start menu: the groups with their name and column, the tile folders with their name and contents, and the order of the tiles. Each tile keeps its size: a wide tile of Windows spans two places across, a large one two places each way, a medium or a small one a single place. A folder has the size of its tile in Windows, and the tiles inside it keep theirs. Places are kept, empty cells included, when every tile of the group stands on whole places, which a small tile does not, and inside a row of this menu. Otherwise the group keeps the order only, each tile with its size. In a folder, a row that Windows leaves incomplete stays so. A folder with a single recognized tile becomes that tile.
- Without a Windows 10 layout to take, the first import is alphabetical. The Shell provides neither the order of Windows nor the pins absent from its catalogue. An app without a usable indication keeps its last known state.
- Each opening asks for a reading in the background. Close requests are merged into one more reading. The layout already loaded stays usable at once.
- A new identity appears in "New". An identifier already present keeps its tile and its group. AUMIDs and Win32 identifiers are compared without regard to case. A shortcut without a resolved identifier keeps its expanded path as a fallback key.
- Removing a tile locally does not unpin it in Windows. It comes back if an unpin then a new pin are seen on two separate readings. A removal in Windows alone leaves the local tile in place.
- Secondary web shortcuts are not imported as apps. An initial replaces a missing icon.
- Shortcuts and programs are opened by the Shell. Packaged apps use [IApplicationActivationManager](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-iapplicationactivationmanager-activateapplication), and desktop identifiers can be resolved through AppsFolder without a shortcut.

The layout is in `%LOCALAPPDATA%\TileinStart\layout.json`. It holds the groups, the tiles, the settings and the last known state of the Windows identifiers. Each save replaces the file through a temporary file. If reading the pins fails, the layout stays intact and adding by hand stays available. In `--diagnostic` mode, the `shell-pins` line gives the number of apps identified as not pinned. The `export` line then gives the total reading time in milliseconds, the number of pins found, the size of the catalogue and the final error, if any. An invalid local file is preserved and reported at startup. Keep `layout.json` to find your manual additions and their settings again. To start over from the Windows menu on purpose, quit the program then rename the local file.

## Start button

UI Automation looks for a single visible button in the main taskbar of Explorer. The first selector is `StartButton`, then the name "Start" or its French form with the button type. The [temporary mouse hook](https://learn.microsoft.com/en-us/windows/win32/winmsg/lowlevelmouseproc) checks the physical point and the root window on press and on release. A release outside the button cancels the opening. The UI Automation search and the operations on apps run outside the mouse callback.

The [keyboard callback](https://learn.microsoft.com/en-us/windows/win32/winmsg/lowlevelkeyboardproc) lets the press on Windows through and follows only the state needed to tell an isolated press from a shortcut. It records no typing. For an isolated press, it sends an unassigned key and the release of Windows to avoid a double opening. This behavior of the Shell may vary with the version of Windows. If sending fails, the original release is passed on.

Both interceptions are removed when switching to the Windows menu and on exit. The application changes neither Explorer nor the settings of the Shell. If the button cannot be identified, clicks stay available to Windows. The automatic start uses the `TileinStart` value of [the Run key of the user](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys), with the path of the application in quotes followed by `--hidden`.

## License

Tile in Start is distributed under the [GNU GPL version 3](LICENSE). The icon picker comes from IconicFolders, by the same author and under the same license. The [WIL](https://github.com/microsoft/wil) header library from Microsoft is included in `external/wil` under the MIT license, with its notices.

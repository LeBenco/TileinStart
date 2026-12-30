# Notification probe

Can Tile in Start show, on a tile, the notifications of its application? This probe reads them with [UserNotificationListener](https://learn.microsoft.com/en-us/windows/apps/design/shell/tiles-and-notifications/notification-listener) and looks for the tile of each sender. It is a separate program: Tile in Start does not use it.

## Usage

```bat
prototype\notifications\build.cmd
powershell -ExecutionPolicy Bypass -File prototype\notifications\Run-Probe.ps1 -VM AgentWin10
```

The second command needs a Hyper-V test machine prepared like the one of the UI tests. It installs the probe there, sends notifications, brings the journals back to `build\notifications\results` and removes what it installed. Add `-Subscribe` to also test the change event.

## Results

Measured on Windows 10 build 19045 and Windows 11 build 26300.10251, with the notification access of the user and of the machine turned on.

| | Windows 10 | Windows 11 |
| --- | --- | --- |
| List with sender and texts, from a package or not | Works | Works |
| Change event, from a package | Works | **Crashes the notification service of Windows** (3 times out of 3, access violation in `wpncore.dll`) |
| Change event, without a package | Refused, 0x80070490 | Refused, 0x80070490 |
| Time to get the list | 12 to 152 ms | 21 to 77 ms |

- Windows asked the user nothing, even when the package did not declare the capability. Tile in Start has to ask.
- Reading the list when the menu opens is enough and works on both systems. The change event must not be used.
- Describing the notifications takes up to 0.25 s more, so the work belongs outside the thread of the window.

The tile of a sender is found in this order:

1. The same application identifier: packaged applications, and classic ones that send under the identifier of their Start menu entry.
2. The program registered to answer the notifications is that of the tile, or is in the same folder and the sender identifier contains that of the tile. Firefox needs this: it sends as `FirefoxToast-308046B0AF4A39CB`, and its tile is `308046B0AF4A39CB`.
3. The same name, the weakest link: Windows Security, and senders known to the registry only.

Not tested: notification access turned off, Firefox on Windows 11, and notifications sent by a real mail application. Those of Edge, Outlook and PowerShell were sent by the test under their identifiers.

# Tile in Start technical notes

See the [README](README.md) for normal installation and use.

## Installation and trust

The [setup program](packaging/setup.cpp) contains the x64 MSIX package and the public certificate used to verify its signature. The [release page](https://github.com/LeBenco/TileinStart/releases/latest) also provides the two files separately.

**Trust applies to the whole computer.** Windows will accept other packages signed with the same certificate. Only approve it if you trust the publisher. The SHA-1 thumbprint shown by setup for the project’s signing certificate is `8506E69A9C96FD3C2FC9E99FDA620B98D0884E4A`.

If the certificate is missing from the computer’s **Trusted People** store, setup asks for permission. Only adding the certificate requires administrator rights. Setup then closes any running copy of the package and installs or updates it for the current user. Updates using the same trusted certificate skip the prompt.

After a first installation, setup starts the app in the background. After an update, the app is as it was before: in the background, with its settings open, or closed.

With `--quiet`, setup shows no window, asks nothing and starts nothing. Its exit code is 0 when the package is installed, 1 when it is not, and 3 when the certificate is not trusted yet. `--trust`, run as administrator, adds the certificate and does nothing else.

On Windows 10 versions 1809 through 1909, enable **Sideload apps** under **Settings → Update & Security → For developers** first. Windows or antivirus software may flag the unfamiliar installer.

### Manual installation

To install the MSIX directly, download it and its matching `TileinStart-devcert.cer`. Verify the thumbprint before trusting the certificate. From the download folder, run this once in an elevated PowerShell window.

```powershell
Import-Certificate -FilePath .\TileinStart-devcert.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople
```

Close Tile in Start. In a regular PowerShell window, substitute the downloaded package’s version for `<version>`.

```powershell
Add-AppxPackage -Path .\TileinStart_<version>_x64.msix
```

### Removal

Uninstall Tile in Start from Windows Settings or run `Get-AppxPackage Benco.TileinStart | Remove-AppxPackage` for the current user.

Removing the app leaves the machine’s trust decision in place. If no other user or package needs the certificate, remove it in an elevated PowerShell window after checking its thumbprint.

```powershell
Remove-Item Cert:\LocalMachine\TrustedPeople\8506E69A9C96FD3C2FC9E99FDA620B98D0884E4A
```

Keep `%LOCALAPPDATA%\TileinStart\layout.json` to reuse your layout. Delete the remaining `TileinStart` folder only if you also want to discard the settings, local translations and logs.

## Build and test

### Environment

Use Visual Studio 2022 Build Tools with MSVC x64 and a Windows 10 or 11 SDK. The reference build uses MSVC 14.44 and SDK 10.0.19041.0. The project uses C++17, Win32 and GDI+, with a statically linked runtime.

From the repository root in Command Prompt, [build.cmd](build.cmd) locates the toolchain and builds the standalone `out\TileinStart.exe`. No certificate is required.

The `prototype` folder holds experiments that the app does not use.

### Tests and workflows

| Commands | What they test |
| --- | --- |
| `build.cmd test` | The model and off-screen rendering. Keep Windows animations enabled. |
| `build.cmd ui`, then [Run-UiTests.ps1](tests/ui/Run-UiTests.ps1) | The menu itself, in a Hyper-V VM whose mouse and keyboard it takes |
| `packaging\pack.cmd`, then [Run-PackageTest.ps1](tests/ui/Run-PackageTest.ps1) | Installation, update, launch and removal, in a Hyper-V VM |
| `build.cmd widgets`, `packaging\pack.cmd`, then [Run-WidgetTests.ps1](tests/widgets/Run-WidgetTests.ps1) | Widgets, on a disposable Windows 11 machine |

Each script describes its options and the machine it needs in its first lines.

On GitHub:

- [Tests](.github/workflows/tests.yml) runs on demand and before each release. It runs the off-screen tests, builds the MSIX and setup, and checks the Chocolatey package.
- [Widgets](.github/workflows/widgets.yml) runs every week, and whenever the widget code changes, on GitHub’s current Windows 11 image for ARM.
- [Release](.github/workflows/release.yml) runs for each version tag. It signs the tested executable’s package and publishes it with the notes from the [changelog](CHANGELOG.md).
- [Chocolatey](.github/workflows/chocolatey.yml) packages and tests a published release on demand. Submission is optional.

### Self-signed certificate

After `build.cmd`, [pack.cmd](packaging/pack.cmd) builds the MSIX, signs it and builds the installer. It uses the code-signing certificate with subject `CN=Benco` in `Cert:\CurrentUser\My`, and creates one if there is none. The subject must match the publisher in [AppxManifest.xml](packaging/AppxManifest.xml).

**Your certificate is not that of the published releases**, even with the same name. A test machine must trust the one that `pack.cmd` exports to `out\TileinStart-devcert.cer`. Keep the same signing key when testing updates. The private key stays in your certificate store. Releases use the publisher’s key, kept in GitHub Actions secrets.

## Windows 11 widgets

Microsoft does not document how other programs can show widgets. [widgets.idl](src/widgets.idl) describes the part of the interface that the app uses. It comes from the metadata of [Dev Home](https://github.com/microsoft/devhome), published under the MIT license. A Windows update can change this interface, hence the weekly test.

The widget service refuses programs without a package, so the standalone executable shows no widgets. The app draws the widgets itself, without their buttons and fields. The weather tile reads the card of Microsoft’s weather widget and goes back to a fixed icon if that card changes.

Widgets get their data from their own apps. Tile in Start only downloads the pictures they refer to, while the menu or a widget is open.

## Translations

Copy [lang/fr.po](lang/fr.po) to `%LOCALAPPDATA%\TileinStart\lang`. For another language, rename the copy using its language tag, such as `de.po`. Edit the `msgstr` entries, save as UTF-8 and restart Tile in Start. User files take precedence over bundled translations. Windows supplies its own language for system dialogs and Shell commands.

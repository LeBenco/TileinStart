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

Use Visual Studio 2022 Build Tools with MSVC x64 and a Windows 10 or 11 SDK. The project uses C++17, Win32 and GDI+, with a statically linked runtime. [build.cmd](build.cmd) locates the toolchain and sets up the x64 environment. The reference build uses MSVC 14.44 and SDK 10.0.19041.0.

Run these commands from the repository root in Command Prompt.

| Command | Result |
| --- | --- |
| `build.cmd` | Builds the standalone `out\TileinStart.exe`. Running it opens settings. No certificate is required. |
| `build.cmd test` | Rebuilds the app and runs model and off-screen rendering tests. Keep Windows animations enabled. |
| `build.cmd ui` | Builds the app and the UI test driver. Run the tests separately in a VM. |
| `build.cmd widgets` | Builds the app and the test of the Windows 11 widgets. Run the test separately, from the package. |
| `packaging\pack.cmd` | Packages the existing executable, signs the MSIX and builds the installer. Run after building the app. |

### Widget interface

[widgets.idl](src/widgets.idl) describes the part of the Windows 11 widget host interface that [the app](src/widgets.cpp) uses. Microsoft does not document this interface. The names, identifiers and member order come from the metadata of [Dev Home](https://github.com/microsoft/devhome), published under the MIT license.

`build.cmd` compiles the description with `midlrt` into `build\widgets`: a C++ header, and the `Microsoft.Windows.Widgets.winmd` file that `pack.cmd` adds to the package. The manifest declares its interfaces so that Windows can carry calls to the widget service. The service refuses programs without a package, so the standalone executable never contacts it. The app draws the cards itself in [card.cpp](src/card.cpp).

The icon of a widget comes from the [manifest](https://learn.microsoft.com/windows/apps/develop/widgets/widget-provider-manifest) of the package that offers it. Many icons are SVG files. [svg.cpp](src/svg.cpp) draws them with Direct2D, which Windows loads only for the first one. It draws the [shapes and gradients](https://learn.microsoft.com/windows/win32/direct2d/svg-support) that icons use, but not text. An icon that cannot be read is replaced with the first letter of the widget's name.

A longer tile has room for a few lines. They come from the texts of the card, without its links and its title. Cards mark the title with [`$host.isHeaderSupported`](https://learn.microsoft.com/windows/apps/develop/widgets/widget-header-customization). The weather tile takes the picture and the temperature from the card of Microsoft's weather widget. That picture only exists as a PNG file of 72 × 72 pixels, so it is never drawn larger: the temperature grows with the tile instead. A tile of three places one way and at least two the other ends with the days to come, which are the last row of the large card. If that card changes, the tile goes back to the fixed icon.

A widget is 300 units wide in every size, so a larger size says more without showing it larger. In full, a tile takes the largest of the three sizes among those that it shows at the largest scale, within 5%. Two places each way and three places each way therefore show the same medium widget, 1.5 times larger in the second case. Two places across are at most 252 units, or 84% of the widget's own width. The window that an icon opens shows the size chosen for the tile, at its own scale. The lines of a longer icon tile still come from the large size, which says the most.

The service also lists widgets that the Windows board draws on its own, from the provider `PeregrineWidgets`. It refuses them to other programs, so the menu leaves them out.

### Widget test

An update of Windows or of its widget service can change this interface. The [widgets.yml](.github/workflows/widgets.yml) workflow checks it every week on GitHub's Windows 11 image, and whenever the widget code changes. GitHub rebuilds that image about once a week with the latest updates.

[widget_tests.cpp](tests/widgets/widget_tests.cpp) uses the app's own widget code with the widgets installed on the machine. It lists them, reads their icons, reads and draws their cards, resizes them, finds them again as a new start would, waits for an update and gives them back to Windows. [Run-WidgetTests.ps1](tests/widgets/Run-WidgetTests.ps1) installs the package, runs the test with its identity, then removes everything. Its report gives the versions of Windows and of the widget service. The run fails with **Widgets broken** when the widgets no longer work, or **Widgets not tested** when the image offers no way to check them.

The image is Windows 11 on ARM, so the app runs under x64 emulation. The test does not open the menu or cover preview builds of Windows. To run it on a test machine, use `build.cmd widgets`, then `packaging\pack.cmd`, and start the script as an administrator.

### Signing a local build

[pack.cmd](packaging/pack.cmd) looks for a code-signing certificate with subject `CN=Benco` in `Cert:\CurrentUser\My`, matching the publisher in [AppxManifest.xml](packaging/AppxManifest.xml). It creates a self-signed certificate if needed. The private key stays in the signing user’s certificate store. Only the public certificate is exported to `out\TileinStart-devcert.cer`.

A newly generated certificate has its own thumbprint, even with the same publisher name. Compare the certificate exported by the script with the signer of the MSIX, especially if several certificates match. A test machine must trust that specific certificate to install the local package. Reuse the same signing key when testing updates.

The manifest supplies the version and architecture for the MSIX and setup filenames. The package includes a second copy of the executable under `signin\` so [the startup task](src/signin.cpp) can launch it silently. Standalone builds use the current user’s Run key with `--hidden` instead. Only the app itself can turn its startup task on: setup starts it with `--hidden --sign-in` when you choose every sign-in.

### VM tests

Use an unlocked Hyper-V test VM with PowerShell Direct. Save the [guest credentials](tests/ui/Guest.ps1) with `Export-Clixml` at `<CredentialRoot>\<VM>\guest-credential.xml`. Pass `-CredentialRoot` to specify the parent directory. In PowerShell, replace `TestVM` with the VM name.

- After `build.cmd ui`, run [`.\tests\ui\Run-UiTests.ps1 -VM TestVM`](tests/ui/Run-UiTests.ps1). The driver controls the VM’s mouse and keyboard using isolated app profiles.
- After packaging, run [`.\tests\ui\Run-PackageTest.ps1 -VM TestVM`](tests/ui/Run-PackageTest.ps1) for installation, launch and removal. Keep an older MSIX in `out\` to test upgrades. The optional `-SignIn` restarts the VM and requires automatic sign-in.

### GitHub Actions

- [Tests](.github/workflows/tests.yml) runs on demand or during a release. It runs the off-screen tests, builds the MSIX and setup, and checks Chocolatey installation and removal.
- [Release](.github/workflows/release.yml) runs when you push a version tag or select an existing tag manually. It checks the tag against the executable and manifest, then signs the MSIX built from the tested executable using the publisher’s PFX from GitHub Actions secrets. It verifies the signature and publishes the files, [release notes](CHANGELOG.md) and `TileinStart-update.txt` with the package size and SHA-256 hash.
- [Chocolatey](.github/workflows/chocolatey.yml) packages and tests a published release on demand. Submission is optional. The release workflow [bundles the signed MSIX and public certificate](packaging/chocolatey/bundle.ps1) in a ZIP. The Chocolatey workflow checks both files against the standalone release assets. Installation downloads only the ZIP and checks all three SHA-256 hashes before trusting the certificate.

## Translations

Copy [lang/fr.po](lang/fr.po) to `%LOCALAPPDATA%\TileinStart\lang`. For another language, rename the copy using its language tag, such as `de.po`. Edit the `msgstr` entries, save as UTF-8 and restart Tile in Start. User files take precedence over bundled translations. Windows supplies its own language for system dialogs and Shell commands.

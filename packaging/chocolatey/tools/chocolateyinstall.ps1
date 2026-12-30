# Install the signed MSIX and public certificate from one release ZIP.
$ErrorActionPreference = 'Stop'

if ((Get-OSArchitectureWidth) -ne 64 -or [Environment]::OSVersion.Version.Build -lt 17763) {
    throw 'Tile in Start requires Windows 10 version 1809 or later, x64.'
}

$folder = Split-Path -Parent $MyInvocation.MyCommand.Definition
$zip = Join-Path $folder 'TileinStart.zip'
$certificate = Join-Path $folder 'TileinStart-devcert.cer'
$package = Join-Path $folder 'TileinStart_@VERSION@.0_x64.msix'

function Get-TileInStartFiles {
    Get-ChocolateyWebFile -PackageName $env:ChocolateyPackageName -FileFullPath $zip `
        -Url64bit '@ZIP_URL@' -Checksum64 '@ZIP_SHA256@' -ChecksumType64 'sha256'
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead($zip)
    try {
        if ($archive.Entries.Count -ne 2) { throw 'Expected only the MSIX and certificate.' }
        foreach ($path in $package, $certificate) {
            $entry = $archive.GetEntry((Split-Path -Leaf $path))
            if (!$entry) { throw "Missing file in the release ZIP: $path" }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $path)
        }
    } finally {
        $archive.Dispose()
    }
    if ((Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash -ne '@PACKAGE_SHA256@' -or
        (Get-FileHash -LiteralPath $certificate -Algorithm SHA256).Hash -ne '@CERTIFICATE_SHA256@') {
        throw 'The extracted MSIX or certificate differs from the release.'
    }
}

# Before Windows 10 version 2004, Windows installs a package that does not come from the Store
# only when its "Sideload apps" setting is on (Settings, Update & Security, For developers).
# When it is off, it is turned on here, and its former value is noted for the uninstallation.
$sideloading = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock'
$note = 'HKLM:\SOFTWARE\TileinStart\Chocolatey'
$turnedOn = $false
$store = 'Cert:\LocalMachine\TrustedPeople'
$trusted = Test-Path -LiteralPath "$store\@CERTIFICATE_THUMBPRINT@"
$imported = $false
try {
    Get-TileInStartFiles
    if ([Environment]::OSVersion.Version.Build -lt 19041) {
        $policy = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Policies\Microsoft\Windows\Appx' -ErrorAction SilentlyContinue).AllowAllTrustedApps
        if ($policy -eq 0) {
            throw 'A policy of this computer forbids the packages that do not come from the Store: Tile in Start cannot be installed.'
        }
        $setting = Get-ItemProperty -LiteralPath $sideloading -ErrorAction SilentlyContinue
        if ($policy -ne 1 -and $setting.AllowAllTrustedApps -ne 1 -and $setting.AllowDevelopmentWithoutDevLicense -ne 1) {
            if (!(Test-Path -LiteralPath $note)) {
                $former = if ($null -eq $setting.AllowAllTrustedApps) { 'absent' } else { [string]$setting.AllowAllTrustedApps }
                New-Item -Path $note -Force | Out-Null
                Set-ItemProperty -LiteralPath $note -Name 'SideloadApps' -Value $former
                $turnedOn = $true
            }
            if (!(Test-Path -LiteralPath $sideloading)) { New-Item -Path $sideloading -Force | Out-Null }
            Set-ItemProperty -LiteralPath $sideloading -Name 'AllowAllTrustedApps' -Value 1 -Type DWord
            Write-Host 'The "Sideload apps" setting of Windows was turned on: this version of Windows needs it for Tile in Start.'
        }
    }

    if (!$trusted) {
        Import-Certificate -FilePath $certificate -CertStoreLocation $store | Out-Null
        $imported = $true
    }
    # For the user who runs Chocolatey. A running Tile in Start is closed, as its update requires.
    Add-AppxPackage -Path $package -ForceApplicationShutdown
} catch {
    # Nothing was installed: what this run changed on the computer is put back.
    if ($imported) { Remove-Item -LiteralPath "$store\@CERTIFICATE_THUMBPRINT@" }
    if ($turnedOn) { & (Join-Path $folder 'restore-sideloading.ps1') }
    throw
} finally {
    foreach ($path in $zip, $package, $certificate) {
        if (Test-Path -LiteralPath $path -PathType Leaf) { Remove-Item -LiteralPath $path -Force }
    }
}

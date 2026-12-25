# Installs Tile in Start from the two files of its GitHub release: the MSIX package and the
# certificate that signs it.
$ErrorActionPreference = 'Stop'

if ((Get-OSArchitectureWidth) -ne 64 -or [Environment]::OSVersion.Version.Build -lt 17763) {
    throw 'Tile in Start requires Windows 10 version 1809 or later, x64.'
}

$folder = Split-Path -Parent $MyInvocation.MyCommand.Definition
$certificate = Join-Path $folder 'TileinStart.cer'
$package = Join-Path $folder 'TileinStart.msix'

Get-ChocolateyWebFile -PackageName $env:ChocolateyPackageName -FileFullPath $certificate `
    -Url64bit '@CERTIFICATE_URL@' -Checksum64 '@CERTIFICATE_SHA256@' -ChecksumType64 'sha256'
Get-ChocolateyWebFile -PackageName $env:ChocolateyPackageName -FileFullPath $package `
    -Url64bit '@PACKAGE_URL@' -Checksum64 '@PACKAGE_SHA256@' -ChecksumType64 'sha256'

# Before Windows 10 version 2004, Windows installs a package that does not come from the Store
# only when its "Sideload apps" setting is on (Settings, Update & Security, For developers).
# When it is off, it is turned on here, and its former value is noted for the uninstallation.
$sideloading = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock'
$note = 'HKLM:\SOFTWARE\TileinStart\Chocolatey'
$turnedOn = $false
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

# The package is signed with its author's own certificate. Windows installs it only on a
# computer whose Trusted People store holds that certificate.
$store = 'Cert:\LocalMachine\TrustedPeople'
$trusted = Test-Path -LiteralPath "$store\@CERTIFICATE_THUMBPRINT@"
Import-Certificate -FilePath $certificate -CertStoreLocation $store | Out-Null

try {
    # For the user who runs Chocolatey. A running Tile in Start is closed, as its update requires.
    Add-AppxPackage -Path $package -ForceApplicationShutdown
} catch {
    # Nothing was installed: what this run changed on the computer is put back.
    if (!$trusted) { Remove-Item -LiteralPath "$store\@CERTIFICATE_THUMBPRINT@" }
    if ($turnedOn) { & (Join-Path $folder 'restore-sideloading.ps1') }
    throw
} finally {
    Remove-Item -LiteralPath $package, $certificate -Force
}

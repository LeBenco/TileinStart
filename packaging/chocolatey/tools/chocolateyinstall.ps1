# Installs Tile in Start from the two files of its GitHub release: the MSIX package and the
# certificate that signs it.
$ErrorActionPreference = 'Stop'

if ((Get-OSArchitectureWidth) -ne 64 -or [Environment]::OSVersion.Version.Build -lt 19041) {
    throw 'Tile in Start requires Windows 10 version 2004 or later, x64.'
}

$folder = Split-Path -Parent $MyInvocation.MyCommand.Definition
$certificate = Join-Path $folder 'TileinStart.cer'
$package = Join-Path $folder 'TileinStart.msix'

Get-ChocolateyWebFile -PackageName $env:ChocolateyPackageName -FileFullPath $certificate `
    -Url64bit '@CERTIFICATE_URL@' -Checksum64 '@CERTIFICATE_SHA256@' -ChecksumType64 'sha256'
Get-ChocolateyWebFile -PackageName $env:ChocolateyPackageName -FileFullPath $package `
    -Url64bit '@PACKAGE_URL@' -Checksum64 '@PACKAGE_SHA256@' -ChecksumType64 'sha256'

# The package is signed with its author's own certificate. Windows installs it only on a
# computer whose Trusted People store holds that certificate.
$store = 'Cert:\LocalMachine\TrustedPeople'
$trusted = Test-Path -LiteralPath "$store\@CERTIFICATE_THUMBPRINT@"
Import-Certificate -FilePath $certificate -CertStoreLocation $store | Out-Null

try {
    # For the user who runs Chocolatey. A running Tile in Start is closed, as its update requires.
    Add-AppxPackage -Path $package -ForceApplicationShutdown
} catch {
    # Nothing was installed: the certificate that this run added does not stay trusted.
    if (!$trusted) { Remove-Item -LiteralPath "$store\@CERTIFICATE_THUMBPRINT@" }
    throw
} finally {
    Remove-Item -LiteralPath $package, $certificate -Force
}

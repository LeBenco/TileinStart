# Installs then removes the Chocolatey package built by pack.ps1, and checks what each step
# leaves. For a machine that can be thrown away, a test machine or a runner: it refuses one that
# already has Tile in Start or trusts its certificate. Needs an administrator PowerShell.
#
#   packaging\chocolatey\check.ps1 -Version 1.2.3 -Certificate out\TileinStart-devcert.cer
param(
    [Parameter(Mandatory)] [string] $Version,
    [Parameter(Mandatory)] [string] $Certificate,
    [string] $Source = (Join-Path $PSScriptRoot '..\..\build\chocolatey')
)

$ErrorActionPreference = 'Stop'

$Source = (Resolve-Path -LiteralPath $Source).Path
$thumbprint = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new((Resolve-Path -LiteralPath $Certificate).Path).Thumbprint
$trusted = "Cert:\LocalMachine\TrustedPeople\$thumbprint"

function Get-Installed { Get-AppxPackage -Name 'Benco.TileinStart' }
# The "Sideload apps" setting of Windows, which the package turns on before Windows 10 version 2004.
function Get-Sideloading { (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock' -ErrorAction SilentlyContinue).AllowAllTrustedApps }
$sideloading = Get-Sideloading

if ((Get-Installed) -or (Test-Path -LiteralPath $trusted)) {
    throw 'This machine already has Tile in Start or trusts its certificate: the check would remove them.'
}

$installed = $false
try {
    choco install tileinstart --version $Version --source $Source --yes --no-progress | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "choco install failed (exit code $LASTEXITCODE)." }
    $installed = $true

    $application = Get-Installed
    if (!$application -or $application.Version -ne "$Version.0" -or $application.Status -ne 'Ok') {
        throw "Tile in Start $Version.0 is not installed (found: $($application.Version) $($application.Status))."
    }
    if (!(Test-Path -LiteralPath (Join-Path $application.InstallLocation 'TileinStart.exe') -PathType Leaf)) {
        throw 'The installed package has no TileinStart.exe.'
    }
    if (!(Test-Path -LiteralPath $trusted)) {
        throw 'The certificate is not in the Trusted People store of the computer.'
    }
} finally {
    if ($installed) {
        choco uninstall tileinstart --yes --no-progress | Out-Host
        $removed = $LASTEXITCODE
    }
}

if ($removed -ne 0) { throw "choco uninstall failed (exit code $removed)." }
if (Get-Installed) { throw 'Tile in Start is still installed after the uninstallation.' }
if (Test-Path -LiteralPath $trusted) { throw 'The certificate is still trusted after the uninstallation.' }
if ((Get-Sideloading) -ne $sideloading -or (Test-Path -LiteralPath 'HKLM:\SOFTWARE\TileinStart')) {
    throw 'The "Sideload apps" setting of Windows is not back to what it was before the installation.'
}

"PASS Chocolatey package $Version`: installation, certificate, uninstallation, settings of Windows put back"

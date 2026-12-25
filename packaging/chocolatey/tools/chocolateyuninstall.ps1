# Removes Tile in Start for the user who runs Chocolatey, then what the installation changed on
# the computer: the certificate in the Trusted People store and, before Windows 10 version 2004,
# the "Sideload apps" setting when the installation had turned it on.
$ErrorActionPreference = 'Stop'

Get-AppxPackage -Name 'Benco.TileinStart' | Remove-AppxPackage

$certificate = 'Cert:\LocalMachine\TrustedPeople\@CERTIFICATE_THUMBPRINT@'
if (Test-Path -LiteralPath $certificate) {
    Remove-Item -LiteralPath $certificate
}

& (Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Definition) 'restore-sideloading.ps1')

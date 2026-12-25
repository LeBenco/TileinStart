# Removes Tile in Start for the user who runs Chocolatey, then the certificate that the
# installation added to the Trusted People store of the computer.
$ErrorActionPreference = 'Stop'

Get-AppxPackage -Name 'Benco.TileinStart' | Remove-AppxPackage

$certificate = 'Cert:\LocalMachine\TrustedPeople\@CERTIFICATE_THUMBPRINT@'
if (Test-Path -LiteralPath $certificate) {
    Remove-Item -LiteralPath $certificate
}

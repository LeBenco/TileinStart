# Build the Chocolatey package from the release ZIP, MSIX and public certificate.
# Download all three files into the same directory before using -Release.
#
#   packaging\chocolatey\pack.ps1 -Package out\TileinStart_1.2.3.0_x64.msix `
#       -Certificate out\TileinStart-devcert.cer `
#       -Release https://github.com/LeBenco/TileinStart/releases/download/v1.2.3
#
# Without -Release, create a local ZIP for the installation test.
param(
    [Parameter(Mandatory)] [string] $Package,
    [Parameter(Mandatory)] [string] $Certificate,
    [string] $Release,
    [string] $Output = (Join-Path $PSScriptRoot '..\..\build\chocolatey')
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

$Package = (Resolve-Path -LiteralPath $Package).Path
$Certificate = (Resolve-Path -LiteralPath $Certificate).Path

$archive = [System.IO.Compression.ZipFile]::OpenRead($Package)
try {
    $reader = [System.IO.StreamReader]::new($archive.GetEntry('AppxManifest.xml').Open())
    try { $identity = ([xml]$reader.ReadToEnd()).Package.Identity } finally { $reader.Dispose() }
} finally {
    $archive.Dispose()
}
if ($identity.Name -ne 'Benco.TileinStart' -or $identity.ProcessorArchitecture -ne 'x64' -or $identity.Version -notmatch '^(\d+\.\d+\.\d+)\.0$') {
    throw "$Package is not a Tile in Start package of a version X.Y.Z.0 ($($identity.Name) $($identity.Version))."
}
$version = $Matches[1]

if ((Split-Path -Leaf $Package) -cne "TileinStart_$version.0_x64.msix") {
    throw "The MSIX filename does not match version $version."
}
$zip = & (Join-Path $PSScriptRoot 'bundle.ps1') -Package $Package -Certificate $Certificate -VerifyOnly:([bool]$Release)
$thumbprint = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($Certificate).Thumbprint

function Get-Address([string] $file) {
    if ($Release) { return "$($Release.TrimEnd('/'))/$(Split-Path -Leaf $file)" }
    return ([Uri]$file).AbsoluteUri
}
$values = @{
    '@VERSION@' = $version
    '@ZIP_URL@' = Get-Address $zip
    '@ZIP_SHA256@' = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    '@PACKAGE_SHA256@' = (Get-FileHash -LiteralPath $Package -Algorithm SHA256).Hash.ToLowerInvariant()
    '@CERTIFICATE_SHA256@' = (Get-FileHash -LiteralPath $Certificate -Algorithm SHA256).Hash.ToLowerInvariant()
    '@CERTIFICATE_THUMBPRINT@' = $thumbprint
}

$Output = [System.IO.Path]::GetFullPath($Output)
$folder = Join-Path $Output 'tileinstart'
if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $folder 'tools') -Force | Out-Null

$encoding = [System.Text.UTF8Encoding]::new($false)
foreach ($name in 'tileinstart.nuspec', 'tools\chocolateyinstall.ps1', 'tools\chocolateyuninstall.ps1', 'tools\restore-sideloading.ps1') {
    $text = [System.IO.File]::ReadAllText((Join-Path $PSScriptRoot $name), $encoding)
    foreach ($value in $values.GetEnumerator()) { $text = $text.Replace($value.Key, $value.Value) }
    if ($text -match '@[A-Z0-9_]+@') { throw "$name still holds the placeholder $($Matches[0])." }
    [System.IO.File]::WriteAllText((Join-Path $folder $name), $text, $encoding)
}

choco pack (Join-Path $folder 'tileinstart.nuspec') --output-directory $Output --no-progress --limit-output | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Chocolatey could not build the package.' }

[pscustomobject]@{ Version = $version; File = Join-Path $Output "tileinstart.$version.nupkg" }

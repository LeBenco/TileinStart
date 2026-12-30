# Create the ZIP for a release or check the published ZIP against its two standalone assets.
param(
    [Parameter(Mandatory)] [string] $Package,
    [Parameter(Mandatory)] [string] $Certificate,
    [switch] $VerifyOnly
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$Package = (Resolve-Path -LiteralPath $Package).Path
$Certificate = (Resolve-Path -LiteralPath $Certificate).Path
$zip = [IO.Path]::ChangeExtension($Package, '.zip')
if ($Package -cnotmatch 'TileinStart_\d+\.\d+\.\d+\.0_x64\.msix$' -or
    (Split-Path -Leaf $Certificate) -cne 'TileinStart-devcert.cer') {
    throw 'Expected the x64 MSIX and public certificate with their release filenames.'
}

$signature = Get-AuthenticodeSignature -LiteralPath $Package
$thumbprint = [Security.Cryptography.X509Certificates.X509Certificate2]::new($Certificate).Thumbprint
# A clean runner does not yet trust the self-signed certificate.
if (!$signature.SignerCertificate -or $signature.SignerCertificate.Thumbprint -ne $thumbprint -or
    $signature.Status -in 'NotSigned', 'HashMismatch') {
    throw "$Certificate does not match the signature of $Package."
}
if (!$VerifyOnly) {
    Compress-Archive -LiteralPath $Package, $Certificate -DestinationPath $zip -Force
}

$archive = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    if ($archive.Entries.Count -ne 2) { throw "Expected exactly two files in $zip." }
    foreach ($path in $Package, $Certificate) {
        $file = Get-Item -LiteralPath $path
        $entry = $archive.GetEntry($file.Name)
        if (!$entry -or $entry.Length -ne $file.Length) { throw "Missing or invalid $($file.Name) in $zip." }
        $stream = $entry.Open()
        try { $hash = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash }
        finally { $stream.Dispose() }
        if ($hash -ne (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash) {
            throw "$($file.Name) in $zip differs from the release file."
        }
    }
} finally {
    $archive.Dispose()
}
$zip

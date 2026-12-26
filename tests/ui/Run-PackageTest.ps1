# Checks the package of the application on a Hyper-V test machine: installation, or update from
# the previous package when there is one, start from the Start entry, removal.
#
#   packaging\pack.cmd
#   powershell -ExecutionPolicy Bypass -File tests\ui\Run-PackageTest.ps1 -VM AgentWin11Pro
#
# pack.cmd names a package after its version: out\TileinStart_<version>_<architecture>.msix. The
# package tested is the one of the version in the manifest, and the update starts from the
# package of the highest earlier version found in out\. When pack.cmd built the setup program,
# out\TileinStart_<version>_<architecture>_setup.exe, the test goes through it: it must refuse
# to install while the certificate is not trusted, add the certificate when asked to with
# administrator rights, then install the package. The
# packages are signed with the development certificate, which the machine trusts for the time of
# the test only. The steps themselves are in package-step.ps1, run on the desktop of the machine.
# With -SignIn the test then checks what starts at sign-in: it turns Tile in Start on, restarts
# the machine, which must sign its user in by itself, and expects the application to be there.
# Results: build\package\<VM>\ (journal.txt, summary.txt).
[CmdletBinding()]
param(
    [string[]]$VM = @('AgentWin10','AgentWin11Pro'),
    [string]$Package,
    [string]$Previous,
    [string]$Setup,
    [string]$Certificate,
    [switch]$SignIn,
    [int]$TimeoutSeconds = 600,
    [string]$CredentialRoot = 'C:\ProgramData\FileSpacerTests'
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Guest.ps1')
$project = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$identity = ([xml](Get-Content -LiteralPath (Join-Path $project 'packaging\AppxManifest.xml') -Raw -Encoding UTF8)).Package.Identity
if (!$Package) { $Package = Join-Path $project "out\TileinStart_$($identity.Version)_$($identity.ProcessorArchitecture).msix" }
if (!$Previous) {
    $Previous = Get-ChildItem -LiteralPath (Join-Path $project 'out') -Filter "TileinStart_*_$($identity.ProcessorArchitecture).msix" |
        ForEach-Object { if ($_.BaseName -match '^TileinStart_(\d+(\.\d+){1,3})_') { [pscustomobject]@{ Path = $_.FullName; Version = [version]$Matches[1] } } } |
        Where-Object { $_.Version -lt [version]$identity.Version } | Sort-Object Version | Select-Object -Last 1 -ExpandProperty Path
}
if (!$Certificate) { $Certificate = Join-Path $project 'out\TileinStart-devcert.cer' }
if (!$Setup) { $Setup = [IO.Path]::ChangeExtension($Package, $null).TrimEnd('.') + '_setup.exe' }
$hasSetup = Test-Path -LiteralPath $Setup
$step = Join-Path $PSScriptRoot 'package-step.ps1'
foreach ($file in $Package, $Certificate) { if (!(Test-Path -LiteralPath $file)) { throw "Missing $file. Run packaging\pack.cmd first." } }
$thumbprint = (New-Object Security.Cryptography.X509Certificates.X509Certificate2 -ArgumentList $Certificate).Thumbprint
$hasPrevious = $Previous -and (Test-Path -LiteralPath $Previous)
Write-Output "Package: $Package"
if ($hasSetup) { Write-Output "Setup program: $Setup" } else { Write-Output 'No setup program: the package is installed directly.' }
if ($hasPrevious) { Write-Output "Update from: $Previous" }
else { Write-Output 'No package of an earlier version: the update is not tested.' }
$failures = 0
foreach ($name in $VM) {
    Write-Output "=== $name"
    $report = Join-Path $project "build\package\$name"
    if (Test-Path -LiteralPath $report) { Remove-Item -LiteralPath $report -Recurse -Force }
    [void](New-Item -ItemType Directory -Force -Path $report)
    $verdict = 'BLOCKED'
    try {
        $session = Open-TestGuest -Name $name -CredentialRoot $CredentialRoot
        try {
            $id = [guid]::NewGuid().ToString('N').Substring(0, 8)
            $root = "C:\TisPackageTest\$id"
            $trusted = Invoke-Command -Session $session -ArgumentList $root, $thumbprint -ScriptBlock {
                param($root, $thumbprint)
                [void](New-Item -ItemType Directory -Force -Path $root)
                Test-Path -LiteralPath "Cert:\LocalMachine\TrustedPeople\$thumbprint"
            }
            $done = $false
            try {
                Copy-Item -ToSession $session -LiteralPath $Package -Destination "$root\new.msix"
                if ($hasPrevious) { Copy-Item -ToSession $session -LiteralPath $Previous -Destination "$root\previous.msix" }
                Copy-Item -ToSession $session -LiteralPath $Certificate -Destination "$root\dev.cer"
                Copy-Item -ToSession $session -LiteralPath $step -Destination "$root\package-step.ps1"
                if ($hasSetup) { Copy-Item -ToSession $session -LiteralPath $Setup -Destination "$root\setup.exe" }
                if (!$trusted) {
                    Invoke-Command -Session $session -ArgumentList $root, $thumbprint, $hasSetup -ScriptBlock {
                        param($root, $thumbprint, $hasSetup)
                        $ErrorActionPreference = 'Stop'
                        if (!$hasSetup) { [void](Import-Certificate -FilePath "$root\dev.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople); return }
                        # This session has administrator rights and no desktop: what the setup program does without a window.
                        $refused = Start-Process -FilePath "$root\setup.exe" -ArgumentList '--quiet' -Wait -PassThru
                        if ($refused.ExitCode -ne 3) { throw "The setup program ended with code $($refused.ExitCode) instead of 3 while the certificate was not trusted." }
                        if (@(Get-AppxPackage -Name 'Benco.TileinStart').Count) { throw 'The setup program installed the package while the certificate was not trusted.' }
                        $added = Start-Process -FilePath "$root\setup.exe" -ArgumentList '--trust' -Wait -PassThru
                        if ($added.ExitCode -ne 0) { throw "The setup program could not add the certificate: code $($added.ExitCode)." }
                        if (!(Test-Path -LiteralPath "Cert:\LocalMachine\TrustedPeople\$thumbprint")) { throw 'The setup program did not add the certificate to the Trusted People of the machine.' }
                    }
                    if ($hasSetup) { Write-Output 'The setup program refused to install before the certificate was trusted, then added it.' }
                }
                foreach ($phase in @('Package') + $(if ($SignIn) { 'BeforeSignIn', 'AfterSignIn' })) {
                    if ($phase -eq 'AfterSignIn') {
                        Invoke-Command -Session $session -ScriptBlock { if ((Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon').AutoAdminLogon -ne '1') { throw 'This machine does not sign its user in by itself.' } }
                        Invoke-Command -Session $session -ScriptBlock { Restart-Computer -Force } -ErrorAction SilentlyContinue
                        Remove-PSSession $session
                        Start-Sleep -Seconds 20
                        $session = $null
                        $until = (Get-Date).AddMinutes(6)
                        while (!$session) {
                            try { $session = Open-TestGuest -Name $name -CredentialRoot $CredentialRoot }
                            catch { if ((Get-Date) -gt $until) { throw } Start-Sleep -Seconds 5 }
                        }
                    }
                    Invoke-Command -Session $session -ArgumentList $root -ScriptBlock { param($root) Remove-Item -LiteralPath "$root\summary.txt" -Force -ErrorAction SilentlyContinue }
                    $done = Invoke-OnGuestDesktop -Session $session -Task "TisPackageTest-$id" -Execute 'powershell.exe' `
                        -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$root\package-step.ps1`" -Root `"$root`" -Phase $phase" `
                        -WorkingDirectory $root -DoneFile "$root\summary.txt" -TimeoutSeconds $TimeoutSeconds
                    Copy-Item -FromSession $session -Path "$root\journal.txt", "$root\summary.txt" -Destination $report -ErrorAction SilentlyContinue
                    if (!$done -or (Get-Content -LiteralPath "$report\summary.txt" -TotalCount 1 -Encoding UTF8) -notlike 'PASS*') { break }
                }
            } finally {
                # The machine goes back to what it was: no certificate, no file, and, when the
                # steps did not finish, whatever they left.
                $left = Invoke-Command -Session $session -ArgumentList $root, $thumbprint, $trusted, $done -ScriptBlock {
                    param($root, $thumbprint, $trusted, $done)
                    if (!$done) { Get-AppxPackage -Name 'Benco.TileinStart' | Remove-AppxPackage -ErrorAction SilentlyContinue }
                    if (!$trusted) { Remove-Item -LiteralPath "Cert:\LocalMachine\TrustedPeople\$thumbprint" -Force -ErrorAction SilentlyContinue }
                    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
                    if (!(Get-ChildItem -LiteralPath 'C:\TisPackageTest' -ErrorAction SilentlyContinue)) { Remove-Item -LiteralPath 'C:\TisPackageTest' -Force -ErrorAction SilentlyContinue }
                    $kept = @()
                    # Once no package of the application is installed, a program that still runs from a
                    # package folder was started by a test, this one or an earlier one: it is stopped.
                    if (!@(Get-AppxPackage -Name 'Benco.TileinStart').Count) {
                        foreach ($orphan in @(Get-Process -Name TileinStart -ErrorAction SilentlyContinue | Where-Object { $_.Path -like '*\WindowsApps\Benco.TileinStart_*' })) {
                            Stop-Process -Id $orphan.Id -Force -ErrorAction SilentlyContinue
                            $kept += "the application still running, started at $($orphan.StartTime.ToString('HH:mm:ss')) (now stopped)"
                        }
                    }
                    if (Test-Path -LiteralPath 'C:\TisPackageTest') { $kept += 'files' }
                    if (!$trusted -and (Test-Path -LiteralPath "Cert:\LocalMachine\TrustedPeople\$thumbprint")) { $kept += 'the certificate' }
                    if (@(Get-AppxPackage -Name 'Benco.TileinStart').Count) { $kept += 'the package' }
                    $kept
                }
            }
            if (Test-Path -LiteralPath "$report\journal.txt") { Get-Content -LiteralPath "$report\journal.txt" -Encoding UTF8 | Write-Output }
            if (!$done) { $verdict = "FAIL the steps did not finish in $TimeoutSeconds s" }
            elseif (@($left).Count) { $verdict = "FAIL left on the machine: $(@($left) -join ', ')" }
            else { $verdict = (Get-Content -LiteralPath "$report\summary.txt" -TotalCount 1 -Encoding UTF8).Trim() }
        } finally {
            Remove-PSSession $session
        }
    } catch {
        $verdict = "BLOCKED $($_.Exception.Message)"
    }
    Write-Output "$name : $verdict"
    if ($verdict -notlike 'PASS*') { $failures++ }
}
exit $failures

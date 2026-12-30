# Runs the notification probe on the desktop of a Hyper-V test machine and brings its journals back.
#
#   prototype\notifications\build.cmd
#   powershell -ExecutionPolicy Bypass -File prototype\notifications\Run-Probe.ps1 -VM AgentWin10
#
# With -Subscribe the probe also asks to be told of the changes. On Windows 11 build 26300.10251 this
# crashes the notification service of the machine, which Windows starts again.
# The machine trusts the development certificate for the time of the run only.
# Results: build\notifications\results\<VM>\.
[CmdletBinding()]
param([string]$VM = 'AgentWin10', [string]$CredentialRoot = 'C:\ProgramData\FileSpacerTests', [int]$TimeoutSeconds = 110, [switch]$Subscribe)
$ErrorActionPreference = 'Stop'
$more = if ($Subscribe) { ' -Subscribe' } else { '' }
$project = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $project 'tests\ui\Guest.ps1')
$build = Join-Path $project 'build\notifications'
$certificate = Join-Path $project 'out\TileinStart-devcert.cer'
$thumbprint = (New-Object Security.Cryptography.X509Certificates.X509Certificate2 -ArgumentList $certificate).Thumbprint
$report = Join-Path $build "results\$VM"
if (Test-Path -LiteralPath $report) { Remove-Item -LiteralPath $report -Recurse -Force }
[void](New-Item -ItemType Directory -Force -Path $report)
$session = Open-TestGuest -Name $VM -CredentialRoot $CredentialRoot
try {
    $root = 'C:\TisProbe'
    $trusted = Invoke-Command -Session $session -ArgumentList $root, $thumbprint -ScriptBlock {
        param($root, $thumbprint)
        if (Test-Path -LiteralPath $root) { throw "$root is already there" }
        [void](New-Item -ItemType Directory -Path $root)
        Test-Path -LiteralPath "Cert:\LocalMachine\TrustedPeople\$thumbprint"
    }
    try {
        foreach ($file in "$build\probe.exe", "$build\Probe.msix", "$build\Bare.msix", $certificate, (Join-Path $PSScriptRoot 'step.ps1')) { Copy-Item -ToSession $session -LiteralPath $file -Destination $root }
        if (!$trusted) { Invoke-Command -Session $session -ArgumentList $root -ScriptBlock { param($root) [void](Import-Certificate -FilePath "$root\TileinStart-devcert.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople) } }
        $done = Invoke-OnGuestDesktop -Session $session -Task 'TisNotificationProbe' -Execute 'powershell.exe' -WorkingDirectory $root -DoneFile "$root\done.txt" -TimeoutSeconds $TimeoutSeconds `
            -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File $root\step.ps1 -Root $root$more"
        Write-Output "finished in time: $done"
        Copy-Item -FromSession $session -Path "$root\*.txt", "$root\*.png" -Destination $report -ErrorAction SilentlyContinue
    } finally {
        Invoke-Command -Session $session -ArgumentList $root, $thumbprint, $trusted -ScriptBlock {
            param($root, $thumbprint, $trusted)
            Get-Process probe -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$root\*" -or $_.Path -like '*\WindowsApps\Benco.TileinStart.*' } | Stop-Process -Force
            Get-AppxPackage -Name 'Benco.TileinStart.Probe' | Remove-AppxPackage
            Get-AppxPackage -Name 'Benco.TileinStart.Bare' | Remove-AppxPackage
            if (!$trusted) { Remove-Item -LiteralPath "Cert:\LocalMachine\TrustedPeople\$thumbprint" -Force -ErrorAction SilentlyContinue }
            Remove-Item -LiteralPath $root -Recurse -Force
            "left: files $(Test-Path $root), certificate $(!$trusted -and (Test-Path "Cert:\LocalMachine\TrustedPeople\$thumbprint")), packages $(@(Get-AppxPackage -Name 'Benco.TileinStart.*').Count)"
        }
    }
} finally { Remove-PSSession $session }

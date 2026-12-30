# Checks that the widgets still work with the version of Windows 11 of this machine: installs the
# package of the application, runs widget_tests.exe with its identity, then removes everything.
# For a machine that can be thrown away, a test machine or a runner: it refuses one that already
# has Tile in Start or trusts its certificate. Needs Windows PowerShell as an administrator, in
# the session of a user. The widget service and its applications stay installed for that user when
# only others had them.
#
#   build.cmd widgets
#   packaging\pack.cmd
#   powershell -ExecutionPolicy Bypass -File tests\widgets\Run-WidgetTests.ps1
#
# The report gives the versions tested, then what the program has seen. Exit code: 0 when the
# widgets work, 1 when they do not, 2 when nothing could be tested: there is no widget service, or
# the program has not run as the application does.
[CmdletBinding()]
param(
    [string]$Package,
    [string]$Certificate,
    [string]$Program,
    [string]$Report,
    [int]$TimeoutSeconds = 300
)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (!$Package) {
    $identity = ([xml](Get-Content -LiteralPath (Join-Path $project 'packaging\AppxManifest.xml') -Raw -Encoding UTF8)).Package.Identity
    $Package = Join-Path $project "out\TileinStart_$($identity.Version)_$($identity.ProcessorArchitecture).msix"
}
if (!$Certificate) { $Certificate = Join-Path $project 'out\TileinStart-devcert.cer' }
if (!$Program) { $Program = Join-Path $project 'build\widget_tests.exe' }
if (!$Report) { $Report = Join-Path $project 'build\widgets\report.txt' }
$Package, $Certificate, $Program = $Package, $Certificate, $Program | ForEach-Object { (Resolve-Path -LiteralPath $_).Path }
$Report = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
[void](New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Report))
function Note([string]$line) {
    Add-Content -LiteralPath $Report -Value $line -Encoding UTF8
    Write-Output $line
}

$name = 'Benco.TileinStart'
$trusted = "Cert:\LocalMachine\TrustedPeople\$([Security.Cryptography.X509Certificates.X509Certificate2]::new($Certificate).Thumbprint)"
if ((Get-AppxPackage -Name $name) -or (Test-Path -LiteralPath $trusted)) {
    throw 'This machine already has Tile in Start or trusts its certificate: the test would remove them.'
}

# The widget service comes from the Store, which updates it apart from Windows.
Set-Content -LiteralPath $Report -Value $null
$windows = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
Note "Windows $($windows.DisplayVersion), build $($windows.CurrentBuild).$($windows.UBR), $env:PROCESSOR_ARCHITECTURE, session $((Get-Process -Id $PID).SessionId)"
$service = 'Microsoft.WidgetsPlatformRuntime'
foreach ($part in $service, 'Microsoft.StartExperiencesApp', 'MicrosoftWindows.Client.WebExperience') {
    # The image of a runner has them, but only for the user who has built it.
    if (!(Get-AppxPackage -Name $part) -and ($other = Get-AppxPackage -AllUsers -Name $part | Select-Object -First 1)) {
        try {
            Add-AppxPackage -RegisterByFamilyName -MainPackage $other.PackageFamilyName
            Note "$part was only installed for others: installed for this user"
        } catch { Note "$part cannot be installed for this user: $($_.Exception.Message)" }
    }
    $found = Get-AppxPackage -Name $part
    Note "$part $(if ($found) { $found.Version -join ', ' } else { 'is not installed' })"
}
if (!(Get-AppxPackage -Name $service)) {
    Note 'NOT TESTED: this user has no widget service.'
    exit 2
}

$seen = Join-Path ([IO.Path]::GetTempPath()) "widget-tests-$([guid]::NewGuid().ToString('N')).txt"
$image = [IO.Path]::GetFileNameWithoutExtension($Program)
$task = 'TileinStartWidgetTests'
$verdict = $null
try {
    [void](Import-Certificate -FilePath $Certificate -CertStoreLocation Cert:\LocalMachine\TrustedPeople)
    Add-AppxPackage -Path $Package
    $family = (Get-AppxPackage -Name $name).PackageFamilyName
    # Without administrator rights, as the application runs: Windows hides the widget service, which
    # each user has installed, from a program that has them.
    $command = "Invoke-CommandInDesktopPackage -PackageFamilyName '$family' -AppId TileinStart -Command '$Program' -Args '`"$seen`"'"
    $action = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -EncodedCommand $([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command)))"
    $principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive -RunLevel Limited
    [void](Register-ScheduledTask -TaskName $task -Action $action -Principal $principal)
    Start-ScheduledTask -TaskName $task
    # The program ends its report with the verdict.
    $until = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    do {
        Start-Sleep -Seconds 1
        $running = Get-Process -Name $image -ErrorAction SilentlyContinue
        $lines = @(if (Test-Path -LiteralPath $seen) { Get-Content -LiteralPath $seen -Encoding UTF8 })
        $verdict = $lines | Where-Object { $_ -match '^(PASS|FAIL|NOT TESTED)' } | Select-Object -Last 1
    } while (!$verdict -and ($running -or !(Test-Path -LiteralPath $seen)) -and [DateTime]::UtcNow -lt $until)
    $lines | Where-Object { $_ -ne $verdict } | ForEach-Object { Note $_ }
    if (!$verdict) { $verdict = if ($running) { "FAIL no answer after $TimeoutSeconds s" } elseif ($lines) { 'FAIL the program has stopped without a verdict' } else { 'NOT TESTED: the program has not started.' } }
} finally {
    Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue
    Get-Process -Name $image -ErrorAction SilentlyContinue | Stop-Process -Force
    Get-AppxPackage -Name $name | Remove-AppxPackage
    Remove-Item -LiteralPath $trusted, $seen -Force -ErrorAction SilentlyContinue
}
Note $verdict
if ($verdict -like 'NOT TESTED*') { exit 2 }
if ($verdict -like 'FAIL*') { exit 1 }
exit 0

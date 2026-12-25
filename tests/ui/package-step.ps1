# The package test, as it runs on the desktop of the test machine (see Run-PackageTest.ps1).
# Installs the previous package when one is given, updates it to the new one, starts the
# application from its Start entry, closes it, removes the package. When the setup program is
# given, the new package is installed by it, and over a running application when there is a
# previous package: the setup program closes it. Everything it adds to the
# machine is removed at the end. Writes journal.txt and, last, summary.txt: PASS or FAIL.
param([string]$Root)
$ErrorActionPreference = 'Stop'
$journal = Join-Path $Root 'journal.txt'
function Note([string]$text) { Add-Content -LiteralPath $journal -Value "$((Get-Date).ToString('HH:mm:ss.fff')) $text" -Encoding UTF8 }
function Expect([bool]$ok, [string]$what) { if (!$ok) { throw $what } }

Add-Type -AssemblyName System.IO.Compression.FileSystem
# What a package says of itself: its name, its version, the identifier and the program of its application.
function Read-Package([string]$file) {
    $zip = [IO.Compression.ZipFile]::OpenRead($file)
    try {
        $reader = New-Object IO.StreamReader($zip.GetEntry('AppxManifest.xml').Open())
        try { $manifest = [xml]$reader.ReadToEnd() } finally { $reader.Dispose() }
    } finally { $zip.Dispose() }
    [pscustomobject]@{
        Name       = $manifest.Package.Identity.Name
        Version    = [version]$manifest.Package.Identity.Version
        Application = $manifest.Package.Applications.Application.Id
        Program    = $manifest.Package.Applications.Application.Executable
    }
}
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Desktop {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string type, string title);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
}
'@
$new = Read-Package (Join-Path $Root 'new.msix')
$image = [IO.Path]::GetFileNameWithoutExtension($new.Program)
function Installed { @(Get-AppxPackage -Name $new.Name) }
function Running { @(Get-Process -Name $image -ErrorAction SilentlyContinue) }
# Starts the application as its Start entry does, waits for its window, then closes it as its
# user would. The window of the menu exists as soon as the program runs, shown or not.
function Start-ThenClose([string]$entry, [version]$version, [string]$label) {
    Expect ((Running).Count -eq 0) "$label`: the application already runs"
    $clock = [Diagnostics.Stopwatch]::StartNew()
    Start-Process "shell:AppsFolder\$entry"
    Wait-ThenClose $version $label $clock
}
# Waits for the window of the application that was just started, then closes it.
function Wait-ThenClose([version]$version, [string]$label, [Diagnostics.Stopwatch]$clock) {
    # Windows starts the application: while it still works on the package that was just
    # installed, this can take much longer than the program itself, which is why the wait is long.
    $window = [IntPtr]::Zero
    while ($clock.Elapsed.TotalSeconds -lt 120) {
        # A null title, not an empty one: PowerShell would pass "" for $null.
        $window = [Desktop]::FindWindowW('TileinStart.Menu', [NullString]::Value)
        if ($window -ne [IntPtr]::Zero) { break }
        Start-Sleep -Milliseconds 250
    }
    if ($window -eq [IntPtr]::Zero) {
        $stuck = @(Running | ForEach-Object { "$($_.Path), started $($_.StartTime.ToString('HH:mm:ss'))" })
        if ($stuck.Count) { throw "$label`: the program runs but did not open its window ($($stuck -join '; '))" }
        throw "$label`: Windows did not start the application in 120 s"
    }
    $owner = 0; [void][Desktop]::GetWindowThreadProcessId($window, [ref]$owner)
    $process = Get-Process -Id $owner
    Note "$label`: started $($process.Path) after $([int]$clock.ElapsedMilliseconds) ms"
    Expect ($process.Path -like "*\WindowsApps\*_$($version)_*\*") "$label`: the program that runs is not the one of version $version"
    Start-Sleep -Seconds 2
    [void][Desktop]::PostMessageW($window, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    Expect ($process.WaitForExit(15000)) "$label`: the application did not leave when closed"
}
$setup = Join-Path $Root 'setup.exe'
$bySetup = Test-Path -LiteralPath $setup
function Install([string]$file, [version]$version, [string]$label) {
    if ($bySetup -and $file -eq 'new.msix') {
        # Without a question: the machine already trusts the certificate.
        $done = Start-Process -FilePath $setup -ArgumentList '--quiet' -Wait -PassThru
        Expect ($done.ExitCode -eq 0) "$label`: the setup program ended with code $($done.ExitCode)"
        Note "$label`: the setup program installed the package"
    } else { Add-AppxPackage -Path (Join-Path $Root $file) }
    $found = Installed
    Expect ($found.Count -eq 1 -and [version]$found[0].Version -eq $version) "$label`: Windows has $(@($found | ForEach-Object { $_.PackageFullName }) -join ', ') after the installation of version $version"
    Note "$label`: installed $($found[0].PackageFullName)"
    Expect (Test-Path -LiteralPath (Join-Path $found[0].InstallLocation $new.Program)) "$label`: the package does not hold $($new.Program)"
    $entry = @(Get-StartApps | Where-Object { $_.AppID -like "$($found[0].PackageFamilyName)!*" })
    Expect ($entry.Count -eq 1) "$label`: the Start menu has $($entry.Count) entries for the package"
    Note "$label`: Start entry `"$($entry[0].Name)`" $($entry[0].AppID)"
    $entry[0].AppID
}
$profileFolder = Join-Path $env:LOCALAPPDATA 'TileinStart'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$verdict = 'FAIL the test did not start'
$clean = $false
try {
    Expect ((Installed).Count -eq 0) 'a package of the application is already installed on this machine: it is left alone'
    Expect ((Running).Count -eq 0) "the application already runs on this machine ($(@(Running | ForEach-Object { "$($_.Path), started $($_.StartTime.ToString('HH:mm:ss'))" }) -join '; '))"
    $clean = $true
    $hadProfile = Test-Path -LiteralPath $profileFolder
    $before = @(); if ($hadProfile) { $before = @(Get-ChildItem -LiteralPath $profileFolder -Force | ForEach-Object { $_.Name }) }
    $hadRun = $null -ne (Get-ItemProperty -LiteralPath $run -Name 'TileinStart' -ErrorAction SilentlyContinue)
    $steps = 'installed, started, closed, removed'
    $previousFile = Join-Path $Root 'previous.msix'
    if (Test-Path -LiteralPath $previousFile) {
        $previous = Read-Package $previousFile
        Expect ($previous.Name -eq $new.Name -and $previous.Version -lt $new.Version) "the previous package is $($previous.Name) $($previous.Version): not an older version of $($new.Name) $($new.Version)"
        $old = Install 'previous.msix' $previous.Version 'previous'
        Start-ThenClose $old $previous.Version 'previous'
        if ($bySetup) {
            # The setup program updates over a running application: it closes it.
            Start-Process "shell:AppsFolder\$old"
            $clock = [Diagnostics.Stopwatch]::StartNew()
            while ((Running).Count -eq 0 -and $clock.Elapsed.TotalSeconds -lt 120) { Start-Sleep -Milliseconds 250 }
            Expect ((Running).Count -eq 1) 'update: the previous version did not start before the setup program'
            Start-Sleep -Seconds 2
        }
        $entry = Install 'new.msix' $new.Version 'update'
        Expect ((Running).Count -eq 0) 'update: the application still runs after its update'
        Start-ThenClose $entry $new.Version 'update'
        # A shortcut or a pin made with the previous version names its entry.
        if ($old -cne $entry) { Start-ThenClose $old $new.Version 'update, by the entry of the previous version' }
        $steps = "updated from $($previous.Version)$(if ($bySetup) { ' by the setup program, over the running application' }), started, closed, removed"
    } else {
        Note 'no previous package: the update is not tested'
        $entry = Install 'new.msix' $new.Version 'installation'
        if ($bySetup) { $steps = 'installed by the setup program, started, closed, removed' }
        Start-ThenClose $entry $new.Version 'installation'
    }
    Remove-AppxPackage -Package (Installed)[0].PackageFullName
    Expect ((Installed).Count -eq 0) 'the package is still there after its removal'
    Expect ((Running).Count -eq 0) 'the application still runs after the removal of its package'
    if ($bySetup) {
        # As a user runs it on a machine that trusts the certificate: nothing is asked, the
        # package is installed and the application starts.
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $done = Start-Process -FilePath $setup -Wait -PassThru
        Expect ($done.ExitCode -eq 0) "the setup program, run as a user does, ended with code $($done.ExitCode)"
        $found = Installed
        Expect ($found.Count -eq 1 -and [version]$found[0].Version -eq $new.Version) 'the setup program, run as a user does, did not install the package'
        Wait-ThenClose $new.Version 'setup program run as a user does' $clock
        Remove-AppxPackage -Package (Installed)[0].PackageFullName
        Expect ((Installed).Count -eq 0) 'the package is still there after its second removal'
        $steps += ', installed again and started by the setup program, removed'
    }
    $verdict = "PASS $($new.Name) $($new.Version): $steps"
} catch {
    $verdict = "FAIL $($_.Exception.Message)"
} finally {
    $ErrorActionPreference = 'Continue'
    if ($clean) {
        # Started and installed by this test: ended and removed by it.
        foreach ($left in Running) { if ($left.Path -like '*\WindowsApps\*') { Stop-Process -Id $left.Id -Force } }
        foreach ($one in Installed) { try { Remove-AppxPackage -Package $one.PackageFullName -ErrorAction Stop } catch { Note "cleaning: $($_.Exception.Message)" } }
        if (Test-Path -LiteralPath $profileFolder) {
            if (!$hadProfile) { Remove-Item -LiteralPath $profileFolder -Recurse -Force -ErrorAction SilentlyContinue }
            else { foreach ($added in @(Get-ChildItem -LiteralPath $profileFolder -Force | Where-Object { $before -notcontains $_.Name })) { Remove-Item -LiteralPath $added.FullName -Recurse -Force -ErrorAction SilentlyContinue } }
        }
        if (!$hadRun) { Remove-ItemProperty -LiteralPath $run -Name 'TileinStart' -ErrorAction SilentlyContinue }
    }
    Note $verdict
    Set-Content -LiteralPath (Join-Path $Root 'summary.txt') -Value $verdict -Encoding UTF8
}

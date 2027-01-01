# The package test, as it runs on the desktop of the test machine (see Run-PackageTest.ps1).
# Installs the previous package when one is given, updates it to the new one, starts the
# application from its Start entry, closes it, removes the package. When the setup program is
# given, its window updates the previous package over the running application, then installs the
# new one again, and for the first time. It also installs it without a window. Everything it adds
# to the machine is removed at the end. Writes journal.txt and, last, summary.txt: PASS or FAIL.
#
# What starts at sign-in takes two runs, with a restart of the machine between them. BeforeSignIn
# turns Tile in Start on, in the previous package when there is one, and leaves the new package
# installed. AfterSignIn expects Windows to have started it by itself, turns it off and removes it.
param([string]$Root, [ValidateSet('Package', 'BeforeSignIn', 'AfterSignIn')] [string]$Phase = 'Package')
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
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr dialog, int id);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowExW(IntPtr parent, IntPtr after, string type, string title);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageTimeoutW(IntPtr window, uint message, IntPtr w, System.Text.StringBuilder l, uint flags, uint wait, out IntPtr result);
    // The visible dialog that has this control.
    static IntPtr Dialog(int control) {
        for (IntPtr found = IntPtr.Zero; (found = FindWindowExW(IntPtr.Zero, found, "#32770", null)) != IntPtr.Zero;)
            if (IsWindowVisible(found) && GetDlgItem(found, control) != IntPtr.Zero) return found;
        return IntPtr.Zero;
    }
    public static IntPtr Settings() { return Dialog(1051); } // STYLE_TABS in src\menu.h
    public static IntPtr Setup() { return Dialog(116); } // SETUP_PANEL in packaging\setup.h
    public static bool Shows(IntPtr dialog, int id) { return IsWindowVisible(GetDlgItem(dialog, id)); }
    public static string Text(IntPtr dialog, int id) {
        var text = new System.Text.StringBuilder(2000); IntPtr unused;
        SendMessageTimeoutW(GetDlgItem(dialog, id), 0x000D, (IntPtr)text.Capacity, text, 2, 5000, out unused);
        return text.ToString();
    }
    public static void Press(IntPtr dialog, int id) { PostMessageW(GetDlgItem(dialog, id), 0x00F5, IntPtr.Zero, IntPtr.Zero); }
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
    } else { Add-AppxPackage -Path (Join-Path $Root $file) -ForceApplicationShutdown }
    Find-Entry $version $label
}
# The entry of the Start menu for the package that was just installed, once both are checked.
function Find-Entry([version]$version, [string]$label) {
    $found = Installed
    Expect ($found.Count -eq 1 -and [version]$found[0].Version -eq $version) "$label`: Windows has $(@($found | ForEach-Object { $_.PackageFullName }) -join ', ') after the installation of version $version"
    Note "$label`: installed $($found[0].PackageFullName)"
    Expect (Test-Path -LiteralPath (Join-Path $found[0].InstallLocation $new.Program)) "$label`: the package does not hold $($new.Program)"
    $entry = @(Get-StartApps | Where-Object { $_.AppID -like "$($found[0].PackageFamilyName)!*" })
    Expect ($entry.Count -eq 1) "$label`: the Start menu has $($entry.Count) entries for the package"
    Note "$label`: Start entry `"$($entry[0].Name)`" $($entry[0].AppID)"
    $entry[0].AppID
}
# Goes through the window of the setup program as its user would: its first page, which must name
# these versions, its button, then its last page. On a first installation, it asks for Tile in
# Start at every sign-in.
function Install-ByWindow([string[]]$named, [string]$label) {
    Expect ([Desktop]::Setup() -eq [IntPtr]::Zero) "$label`: a setup window is already open"
    $process = Start-Process -FilePath $setup -PassThru
    [void]$process.Handle # Kept, or its exit code is lost.
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while (($window = [Desktop]::Setup()) -eq [IntPtr]::Zero) {
        Expect (!$process.HasExited -and $clock.Elapsed.TotalSeconds -lt 60) "$label`: the setup program did not open its window"
        Start-Sleep -Milliseconds 100
    }
    Start-Sleep -Milliseconds 500
    $said = "$([Desktop]::Text($window, 105)). $([Desktop]::Text($window, 106))" # SETUP_HEADING, SETUP_SUBHEADING
    Note "$label`: the window opened in $($clock.ElapsedMilliseconds) ms: $said"
    foreach ($one in $named) { Expect ($said -like "*$one*") "$label`: the window does not name version $one" }
    Expect ([Desktop]::Shows($window, 109) -eq !$named.Count) "$label`: only a first installation asks when to start" # SETUP_ALWAYS
    if (!$named.Count) { [Desktop]::Press($window, 109) }
    [Desktop]::Press($window, 1)
    $clock.Restart()
    # Its last page has no Cancel button.
    while ([Desktop]::Shows($window, 2)) {
        Expect (!$process.HasExited -and $clock.Elapsed.TotalSeconds -lt 180) "$label`: the setup program did not reach its last page: $([Desktop]::Text($window, 114))"
        Start-Sleep -Milliseconds 100
    }
    $details = [Desktop]::Text($window, 114) -replace '\s*[\r\n]+\s*', ' | ' # SETUP_DETAILS
    Note "$label`: $([Desktop]::Text($window, 105)) after $($clock.ElapsedMilliseconds) ms: $details"
    Expect (![Desktop]::Shows($window, 114)) "$label`: the setup program could not install the package: $details"
    [Desktop]::Press($window, 1)
    Expect ($process.WaitForExit(15000)) "$label`: the setup program did not close"
    Expect ($process.ExitCode -eq 0) "$label`: the setup program ended with code $($process.ExitCode)"
}
# The setup program has started the application: out of sight, in use now and at every sign-in.
function Expect-Hidden([version]$version, [string]$label) {
    $entry = Find-Entry $version $label
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while (($menu = [Desktop]::FindWindowW('TileinStart.Menu', [NullString]::Value)) -eq [IntPtr]::Zero) {
        Expect ($clock.Elapsed.TotalSeconds -lt 120) "$label`: the setup program did not start the application"
        Start-Sleep -Milliseconds 250
    }
    Start-Sleep -Seconds 3
    Expect (![Desktop]::IsWindowVisible($menu) -and [Desktop]::Settings() -eq [IntPtr]::Zero) "$label`: the application shows itself"
    $settings = Open-Settings $entry $label
    Expect-Start $settings $true $label
    [Desktop]::Press($settings, 2)
    Start-Sleep -Seconds 1
}
function Remove-Installed([string]$label) {
    Remove-AppxPackage -Package (Installed)[0].PackageFullName
    Expect ((Installed).Count -eq 0) "$label`: the package is still there after its removal"
    Expect ((Running).Count -eq 0) "$label`: the application still runs after the removal of its package"
}
# Opens the settings by the Start entry, whether the application runs or not.
function Open-Settings([string]$entry, [string]$label) {
    Start-Process "shell:AppsFolder\$entry"
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while (($window = [Desktop]::Settings()) -eq [IntPtr]::Zero) {
        Expect ($clock.Elapsed.TotalSeconds -lt 120) "$label`: the settings did not open"
        Start-Sleep -Milliseconds 250
    }
    $window
}
# What the settings say: the menu in use (ACTIVE_START), then what starts at sign-in (LOGIN_START).
function Expect-Start([IntPtr]$window, [bool]$on, [string]$label) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        Start-Sleep -Milliseconds 250
        $said = [Desktop]::Text($window, 1035), [Desktop]::Text($window, 1036)
        $shown = @($said | Where-Object { ($_ -like '*Tile in Start*') -eq $on }).Count
    } until ($shown -eq 2 -or $clock.Elapsed.TotalSeconds -ge 15)
    Expect ($shown -eq 2) "$label`: the settings say `"$($said -join '", "')`""
    Note "$label`: $($said -join ', ')"
}
$profileFolder = Join-Path $env:LOCALAPPDATA 'TileinStart'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$verdict = 'FAIL the test did not start'
$clean = $false
$kept = Join-Path $Root 'machine.json' # What the machine had, from one run to the other.
if ($Phase -eq 'AfterSignIn') { try {
    $machine = Get-Content -LiteralPath $kept -Raw -Encoding UTF8 | ConvertFrom-Json
    $hadProfile = $machine.hadProfile; $before = @($machine.before); $hadRun = $machine.hadRun
    $clean = $true
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while (($window = [Desktop]::FindWindowW('TileinStart.Menu', [NullString]::Value)) -eq [IntPtr]::Zero) {
        Expect ($clock.Elapsed.TotalSeconds -lt 180) 'sign-in: Windows did not start the application in 180 s'
        Start-Sleep -Milliseconds 500
    }
    $owner = 0; [void][Desktop]::GetWindowThreadProcessId($window, [ref]$owner)
    $process = Get-Process -Id $owner
    Expect ($process.Path -like "*\WindowsApps\*_$($new.Version)_*\*") "sign-in: $($process.Path) runs, not version $($new.Version)"
    Start-Sleep -Seconds 5
    Expect (![Desktop]::IsWindowVisible($window) -and [Desktop]::Settings() -eq [IntPtr]::Zero) 'sign-in: the application shows itself'
    Note "sign-in: Windows started $($process.Path) at $($process.StartTime.ToString('HH:mm:ss')), out of sight"
    $entry = @(Get-StartApps | Where-Object { $_.AppID -like "$((Installed)[0].PackageFamilyName)!*" })[0].AppID
    $settings = Open-Settings $entry 'after sign-in'
    Expect-Start $settings $true 'after sign-in'
    [Desktop]::Press($settings, 1034) # SWITCH_START
    Expect-Start $settings $false 'turned off'
    [Desktop]::Press($settings, 2)
    Expect ($process.WaitForExit(15000)) 'turned off: the application did not leave with its settings'
    $settings = Open-Settings $entry 'opened again'
    Expect-Start $settings $false 'opened again'
    [Desktop]::Press($settings, 2)
    $verdict = "PASS $($new.Name) $($new.Version): started by Windows at sign-in, out of sight, then turned off"
} catch { $verdict = "FAIL $($_.Exception.Message)" } } else { try {
    Expect ((Installed).Count -eq 0) 'a package of the application is already installed on this machine: it is left alone'
    Expect ((Running).Count -eq 0) "the application already runs on this machine ($(@(Running | ForEach-Object { "$($_.Path), started $($_.StartTime.ToString('HH:mm:ss'))" }) -join '; '))"
    $clean = $true
    $hadProfile = Test-Path -LiteralPath $profileFolder
    $before = @(); if ($hadProfile) { $before = @(Get-ChildItem -LiteralPath $profileFolder -Force | ForEach-Object { $_.Name }) }
    $hadRun = $null -ne (Get-ItemProperty -LiteralPath $run -Name 'TileinStart' -ErrorAction SilentlyContinue)
    $steps = 'installed, started, closed, removed'
    $previousFile = Join-Path $Root 'previous.msix'
    if ($Phase -eq 'BeforeSignIn') {
        [pscustomobject]@{ hadProfile = $hadProfile; before = $before; hadRun = $hadRun } | ConvertTo-Json | Set-Content -LiteralPath $kept -Encoding UTF8
        $hasPrevious = Test-Path -LiteralPath $previousFile
        $entry = if ($hasPrevious) { Install 'previous.msix' (Read-Package $previousFile).Version 'previous' } else { Install 'new.msix' $new.Version 'installation' }
        $settings = Open-Settings $entry 'first start'
        Expect-Start $settings $false 'first start'
        [Desktop]::Press($settings, 1034)
        Expect-Start $settings $true 'turned on'
        if ($hasPrevious) {
            # The choice made with the previous version stands after the update.
            [Desktop]::Press($settings, 2)
            $entry = Install 'new.msix' $new.Version 'update'
            $settings = Open-Settings $entry 'updated'
            Expect-Start $settings $true 'updated'
        }
        [Desktop]::Press($settings, 2)
        Expect ($null -eq (Get-ItemProperty -LiteralPath $run -Name 'TileinStart' -ErrorAction SilentlyContinue)) 'the Run key of Windows has an entry: it is not the startup task that would be tested'
        $steps = 'turned on, ready for the next sign-in'
    } elseif (Test-Path -LiteralPath $previousFile) {
        $previous = Read-Package $previousFile
        Expect ($previous.Name -eq $new.Name -and $previous.Version -lt $new.Version) "the previous package is $($previous.Name) $($previous.Version): not an older version of $($new.Name) $($new.Version)"
        $old = Install 'previous.msix' $previous.Version 'previous'
        Start-ThenClose $old $previous.Version 'previous'
        if ($bySetup) {
            # The setup program updates over a running application: it closes it, then opens it
            # as it was, here with its settings.
            [void](Open-Settings $old 'before the update')
            Start-Sleep -Seconds 2
            Install-ByWindow @($previous.Version, $new.Version) 'update'
            $entry = Find-Entry $new.Version 'update'
            $clock = [Diagnostics.Stopwatch]::StartNew()
            while ([Desktop]::Settings() -eq [IntPtr]::Zero) {
                Expect ($clock.Elapsed.TotalSeconds -lt 120) 'update: the settings that were open did not come back'
                Start-Sleep -Milliseconds 250
            }
            Wait-ThenClose $new.Version 'update, settings open again' $clock
        } else {
            $entry = Install 'new.msix' $new.Version 'update'
            Expect ((Running).Count -eq 0) 'update: the application still runs after its update'
        }
        Start-ThenClose $entry $new.Version 'update'
        # A shortcut or a pin made with the previous version names its entry.
        if ($old -cne $entry) { Start-ThenClose $old $new.Version 'update, by the entry of the previous version' }
        $steps = "updated from $($previous.Version)$(if ($bySetup) { ' by the setup window, over the running application' }), started, closed, removed"
    } else {
        Note 'no previous package: the update is not tested'
        $entry = Install 'new.msix' $new.Version 'installation'
        if ($bySetup) { $steps = 'installed by the setup program, started, closed, removed' }
        Start-ThenClose $entry $new.Version 'installation'
    }
    if ($Phase -eq 'Package') { Remove-Installed 'removal' }
    if ($bySetup -and $Phase -eq 'Package') {
        # Without a window, then over the same version. Neither starts what did not run.
        [void](Install 'new.msix' $new.Version 'without a window')
        Install-ByWindow @($new.Version) 'same version'
        [void](Find-Entry $new.Version 'same version')
        Start-Sleep -Seconds 3
        Expect ((Running).Count -eq 0) 'same version: the setup program started the application, which did not run'
        Remove-Installed 'second removal'
        # The first installation, with Tile in Start at every sign-in.
        Install-ByWindow @() 'first installation'
        Expect-Hidden $new.Version 'first installation'
        # Once more, over the menu in use: it comes back, and what was chosen stands.
        Install-ByWindow @($new.Version) 'over the menu in use'
        Expect-Hidden $new.Version 'over the menu in use'
        Wait-ThenClose $new.Version 'over the menu in use' ([Diagnostics.Stopwatch]::StartNew())
        Remove-Installed 'last removal'
        $steps += ', installed by the setup program without a window, again and for the first time, removed'
    }
    $verdict = "PASS $($new.Name) $($new.Version): $steps"
} catch {
    $verdict = "FAIL $($_.Exception.Message)"
} }
& {
    $ErrorActionPreference = 'Continue'
    if ($clean -and !($Phase -eq 'BeforeSignIn' -and $verdict -like 'PASS*')) {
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

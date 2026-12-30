# The notification probe, as it runs on the desktop of the test machine (see Run-Probe.ps1).
# Runs the probe without a package, then in each of its two packages, while notifications come
# from several kinds of applications. Answers yes to the question Windows asks for the probe.
# Puts everything back, then writes journal.txt and, last, done.txt.
param([string]$Root, [switch]$Subscribe)
$ErrorActionPreference = 'Stop'
$journal = Join-Path $Root 'journal.txt'
function Note([string]$text) { Add-Content -LiteralPath $journal -Value "$((Get-Date).ToString('HH:mm:ss.fff'))`t$text" -Encoding UTF8 }
Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes
Add-Type @'
using System; using System.Runtime.InteropServices;
[ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IApplicationActivationManager { [PreserveSig] int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string id, [MarshalAs(UnmanagedType.LPWStr)] string arguments, int options, out uint process); }
public static class Applications {
    public static uint Start(string id, string arguments) {
        uint process;
        var manager = (IApplicationActivationManager)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")));
        Marshal.ThrowExceptionForHR(manager.ActivateApplication(id, arguments, 0, out process));
        return process;
    }
}
'@
[void][Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime]
[void][Windows.Data.Xml.Dom.XmlDocument, Windows.Data.Xml.Dom, ContentType = WindowsRuntime]
$automation = [Windows.Automation.AutomationElement]
$everything = [Windows.Automation.Condition]::TrueCondition
function Windows-Shown { $automation::RootElement.FindAll([Windows.Automation.TreeScope]::Children, $everything) }
function Save-Screen([string]$name) {
    $bounds = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $image = New-Object Drawing.Bitmap $bounds.Width, $bounds.Height
    $graphics = [Drawing.Graphics]::FromImage($image)
    $graphics.CopyFromScreen($bounds.Location, [Drawing.Point]::Empty, $bounds.Size)
    $graphics.Dispose(); $image.Save("$Root\$name.png"); $image.Dispose()
}
# Waits until the probe is ready. A question that names the probe gets a yes.
function Wait-Ready([string]$label, [string]$log, $before) {
    $until = (Get-Date).AddSeconds(20)
    $asked = $false
    while ((Get-Date) -lt $until) {
        if ((Test-Path -LiteralPath $log) -and (Select-String -LiteralPath $log -Pattern "`tready$" -Quiet)) { Note "$label is ready, question asked: $asked"; return }
        if (!$asked) {
            foreach ($window in Windows-Shown) {
                if ($before -contains $window.Current.NativeWindowHandle -or $window.Current.ClassName -eq 'TileinStart.NotificationProbe') { continue }
                $parts = @($window.FindAll([Windows.Automation.TreeScope]::Descendants, $everything))
                $words = @($parts | ForEach-Object { $_.Current.Name } | Where-Object { $_ }) -join ' / '
                if ("$($window.Current.Name) $words" -notmatch 'probe') { continue }
                $yes = $parts | Where-Object { $_.Current.ControlType -eq [Windows.Automation.ControlType]::Button -and $_.Current.Name -match '^(Oui|Yes|Autoriser|Allow)$' } | Select-Object -First 1
                if (!$yes) { continue }
                Note "$label, question: $words"
                Save-Screen "question-$label"
                $yes.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
                $asked = $true
                break
            }
        }
        Start-Sleep -Milliseconds 300
    }
    Save-Screen "not-ready-$label"
    Note "$label did not become ready"
}
function Send-Toast([string]$application, [string]$what) {
    try {
        $xml = New-Object Windows.Data.Xml.Dom.XmlDocument
        $xml.LoadXml("<toast><visual><binding template='ToastGeneric'><text>TisProbe $what</text><text>sent $((Get-Date).ToString('HH:mm:ss.fff'))</text></binding></visual></toast>")
        $toast = New-Object Windows.UI.Notifications.ToastNotification $xml
        $toast.Tag = 'TisProbe'; $toast.Group = 'TisProbe'
        $notifier = [Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier($application)
        $notifier.Show($toast)
        Note "sent for $what ($application), setting: $($notifier.Setting)"
    } catch { Note "not sent for $what ($application): $($_.Exception.Message)" }
    Start-Sleep -Milliseconds 1200
}
$keys = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Notifications\Settings',
        'HKCU:\Software\Microsoft\Windows\CurrentVersion\PushNotifications\Backup',
        'HKCU:\Software\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\userNotificationListener'
function Children([string]$key) { @(Get-ChildItem -LiteralPath $key -ErrorAction SilentlyContinue | ForEach-Object { $_.PSChildName }) }
$known = @{}; foreach ($key in $keys) { $known[$key] = Children $key }
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'TisProbe registry.lnk'
$registered = 'HKCU:\Software\Classes\AppUserModelId\TisProbe.RegistryOnly'
$powershell = '{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\WindowsPowerShell\v1.0\powershell.exe'
$outlook = 'Microsoft.OutlookForWindows_8wekyb3d8bbwe!Microsoft.OutlookforWindows'
$senders = @{ 'classic with a shortcut identifier' = 'MSEdge'; 'classic without an identifier' = $powershell; 'packaged' = $outlook; 'registry only' = 'TisProbe.RegistryOnly' }
$browser = "$env:ProgramFiles\Mozilla Firefox\firefox.exe"
# Only the Firefox of this test, known by its profile. Its content processes end with it.
function Own-Firefox { @(Get-CimInstance Win32_Process -Filter "Name='firefox.exe'" | Where-Object { $_.CommandLine -like "*$Root\firefox*" }) }
$job = $null
$more = if ($Subscribe) { ' --subscribe' } else { '' }
try {
    # An application that shows notifications under an identifier its shortcut does not have.
    [void](New-Item -Path $registered -Force)
    [void](New-ItemProperty -Path $registered -Name DisplayName -Value 'TisProbe registry')
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
    $link.TargetPath = "$Root\probe.exe"; $link.Save()

    $before = @(Windows-Shown | ForEach-Object { $_.Current.NativeWindowHandle })
    Start-Process -FilePath "$Root\probe.exe" -ArgumentList "--out=$Root\unpackaged.txt --seconds=6$more"
    Wait-Ready 'unpackaged' "$Root\unpackaged.txt" $before
    Start-Sleep -Seconds 1
    Send-Toast 'MSEdge' 'while unpackaged'
    Start-Sleep -Seconds 4

    foreach ($name in 'Probe', 'Bare') {
        Add-AppxPackage -Path "$Root\$name.msix"
        $family = (Get-AppxPackage -Name "Benco.TileinStart.$name").PackageFamilyName
        $before = @(Windows-Shown | ForEach-Object { $_.Current.NativeWindowHandle })
        $seconds = if ($name -eq 'Probe') { 28 } else { 8 }
        $process = [Applications]::Start("$family!Probe", "--out=$Root\$name.txt --seconds=$seconds --toast$more")
        Wait-Ready $name "$Root\$name.txt" $before
        if ($name -eq 'Bare') { Send-Toast 'MSEdge' 'to the bare package' }
        else {
            foreach ($what in $senders.Keys) { Send-Toast $senders[$what] $what }
            if (Test-Path -LiteralPath $browser) {
                # A real application: a web page that shows a notification in Firefox, on a profile of its own.
                [void](New-Item -ItemType Directory -Force -Path "$Root\firefox")
                'permissions.default.desktop-notification", 1', 'dom.webnotifications.requireuserinteraction", false', 'browser.shell.checkDefaultBrowser", false',
                'browser.aboutwelcome.enabled", false', 'datareporting.policy.dataSubmissionEnabled", false', 'browser.startup.homepage_override.mstone", "ignore"' |
                    ForEach-Object { "user_pref(`"$_);" } | Set-Content -LiteralPath "$Root\firefox\user.js" -Encoding ASCII
                $job = Start-Job -ScriptBlock {
                    $server = New-Object Net.HttpListener
                    $server.Prefixes.Add('http://localhost:8765/'); $server.Start()
                    $page = [Text.Encoding]::UTF8.GetBytes("<!doctype html><title>TisProbe</title><script>new Notification('TisProbe Firefox',{body:'sent '+new Date().toLocaleTimeString()})</script>")
                    # It ends by itself: a job that waits for a request without end cannot be stopped.
                    $until = (Get-Date).AddSeconds(15)
                    while ((Get-Date) -lt $until) {
                        $request = $server.BeginGetContext($null, $null)
                        while (!$request.AsyncWaitHandle.WaitOne(250)) { if ((Get-Date) -ge $until) { return } }
                        $context = $server.EndGetContext($request)
                        $context.Response.ContentType = 'text/html'
                        $context.Response.OutputStream.Write($page, 0, $page.Length)
                        $context.Response.Close()
                    }
                }
                Start-Sleep -Seconds 1
                Start-Process -FilePath $browser -ArgumentList '-no-remote', '-profile', "`"$Root\firefox`"", 'http://localhost:8765/'
                Note 'Firefox started'
                Start-Sleep -Seconds 10
                Save-Screen 'firefox'
            }
            [Windows.UI.Notifications.ToastNotificationManager]::History.Remove('TisProbe', 'TisProbe', $powershell)
            Note 'removed the one of the classic application without an identifier'
        }
        Wait-Process -Id $process -Timeout 40 -ErrorAction SilentlyContinue
        if ($name -eq 'Probe') {
            $process = [Applications]::Start("$family!Probe", "--out=$Root\Probe-again.txt --seconds=4$more")
            Wait-Ready 'Probe-again' "$Root\Probe-again.txt" @(Windows-Shown | ForEach-Object { $_.Current.NativeWindowHandle })
            Wait-Process -Id $process -Timeout 15 -ErrorAction SilentlyContinue
        }
    }
} catch { Note "FAILED: $($_ | Out-String)" }
finally {
    $ErrorActionPreference = 'Continue'
    foreach ($own in Own-Firefox) { Get-Process -Id $own.ProcessId -ErrorAction SilentlyContinue | ForEach-Object { [void]$_.CloseMainWindow() } }
    Start-Sleep -Seconds 2
    foreach ($own in Own-Firefox) { Stop-Process -Id $own.ProcessId -Force -ErrorAction SilentlyContinue }
    if ($job) { [void](Wait-Job $job -Timeout 10); Remove-Job $job -Force }
    $history = [Windows.UI.Notifications.ToastNotificationManager]::History
    foreach ($application in @($senders.Values) + 'FirefoxToast-308046B0AF4A39CB') {
        try {
            $all = @($history.GetHistory($application))
            $mine = @($all | Where-Object { $_.Content.InnerText -like 'TisProbe*' })
            # Firefox gives its notifications no group: they go together, when all of them are of this test.
            if ($mine.Count -and $mine.Count -eq $all.Count) { $history.Clear($application) }
            else { foreach ($toast in $mine) { $history.Remove($toast.Tag, $toast.Group, $application) } }
            Note "notifications of $application`: $($mine.Count) of this test out of $($all.Count)"
        }
        catch { Note "notifications of $application`: $($_.Exception.Message)" }
    }
    foreach ($name in 'Probe', 'Bare') { Get-AppxPackage -Name "Benco.TileinStart.$name" | Remove-AppxPackage }
    Remove-Item -LiteralPath $shortcut, $registered -Recurse -Force -ErrorAction SilentlyContinue
    foreach ($key in $keys) {
        foreach ($child in Children $key) {
            if ($known[$key] -contains $child) { continue }
            Note "new key: $key\$child"
            if ($child -match '^(TisProbe\.|Benco\.TileinStart\.(Probe|Bare)_)') { Remove-Item -LiteralPath "$key\$child" -Recurse -Force }
        }
    }
    'done' | Out-File -LiteralPath "$Root\done.txt"
}

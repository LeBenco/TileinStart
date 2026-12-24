# Runs the interface tests (build\ui_tests.exe) on the interactive desktop of a Hyper-V test
# machine, so that they can take its mouse and keyboard, and brings the results back.
#
#   build.cmd ui
#   powershell -ExecutionPolicy Bypass -File tests\ui\Run-UiTests.ps1 -VM AgentWin10 -Case folder,search
#
# How the machine is reached: see Guest.ps1.
# Results: build\ui\<VM>\ (journal.txt, results.tsv, summary.txt, a picture for each failure).
[CmdletBinding()]
param(
    [string[]]$VM = @('AgentWin10','AgentWin11Pro'),
    [string[]]$Case = @(),
    [int]$TimeoutSeconds = 1500,
    [string]$CredentialRoot = 'C:\ProgramData\FileSpacerTests'
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Guest.ps1')
# With -File, PowerShell gives "a,b" as one name.
$VM = @($VM | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Case = @($Case | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$project = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$app = Join-Path $project 'out\TileinStart.exe'
$driver = Join-Path $project 'build\ui_tests.exe'
foreach ($file in $app, $driver) { if (!(Test-Path -LiteralPath $file)) { throw "Missing $file. Run build.cmd ui first." } }
$failures = 0
foreach ($name in $VM) {
    Write-Output "=== $name"
    $report = Join-Path $project "build\ui\$name"
    if (Test-Path -LiteralPath $report) { Remove-Item -LiteralPath $report -Recurse -Force }
    [void](New-Item -ItemType Directory -Force -Path $report)
    $verdict = 'BLOCKED'
    try {
        $session = Open-TestGuest -Name $name -CredentialRoot $CredentialRoot
        try {
            $id = [guid]::NewGuid().ToString('N').Substring(0, 8)
            $root = "C:\TisUiTests\$id"
            Invoke-Command -Session $session -ArgumentList $root -ScriptBlock { param($root) [void](New-Item -ItemType Directory -Force -Path $root) }
            Copy-Item -ToSession $session -LiteralPath $app -Destination "$root\TileinStart.exe"
            Copy-Item -ToSession $session -LiteralPath $driver -Destination "$root\ui_tests.exe"
            $arguments = "--app `"$root\TileinStart.exe`" --out `"$root\results`""
            foreach ($one in $Case) { $arguments += " --case $one" }
            $done = Invoke-OnGuestDesktop -Session $session -Task "TisUiTests-$id" -Execute "$root\ui_tests.exe" -Argument $arguments `
                -WorkingDirectory $root -DoneFile "$root\results\summary.txt" -TimeoutSeconds $TimeoutSeconds
            # Whatever this run started and left behind is its own to stop.
            $left = Invoke-Command -Session $session -ArgumentList $root -ScriptBlock {
                param($root)
                $left = @(Get-Process -Name ui_tests, TileinStart -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$root\*" })
                foreach ($process in $left) { Stop-Process -Id $process.Id -Force }
                @($left | ForEach-Object { $_.Name })
            }
            Copy-Item -FromSession $session -Path "$root\results\*" -Destination $report -ErrorAction SilentlyContinue
            Invoke-Command -Session $session -ArgumentList $root -ScriptBlock {
                param($root)
                Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
                if (!(Get-ChildItem -LiteralPath 'C:\TisUiTests' -ErrorAction SilentlyContinue)) { Remove-Item -LiteralPath 'C:\TisUiTests' -Force -ErrorAction SilentlyContinue }
            }
            if (Test-Path -LiteralPath "$report\results.tsv") { Get-Content -LiteralPath "$report\results.tsv" -Encoding UTF8 -ErrorAction SilentlyContinue | Write-Output }
            if (!$done) { $verdict = "FAIL the run did not finish in $TimeoutSeconds s" }
            elseif (@($left).Count) { $verdict = "FAIL left running: $(@($left) -join ', ')" }
            else { $verdict = (Get-Content -LiteralPath "$report\summary.txt" -TotalCount 1).Trim() }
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

# Gives the "Sideload apps" setting of Windows the value it had before the installation of
# Tile in Start turned it on. Does nothing when the installation did not change it.
$note = 'HKLM:\SOFTWARE\TileinStart\Chocolatey'
$former = (Get-ItemProperty -LiteralPath $note -ErrorAction SilentlyContinue).SideloadApps
if ($null -eq $former) { return }

$sideloading = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock'
if ($former -eq 'absent') {
    Remove-ItemProperty -LiteralPath $sideloading -Name 'AllowAllTrustedApps' -ErrorAction SilentlyContinue
} else {
    Set-ItemProperty -LiteralPath $sideloading -Name 'AllowAllTrustedApps' -Value ([int]$former) -Type DWord
}
Remove-Item -LiteralPath $note
$parent = Split-Path -Parent $note
if (!(Get-ChildItem -LiteralPath $parent) -and !(Get-Item -LiteralPath $parent).Property) { Remove-Item -LiteralPath $parent }
Write-Host 'The "Sideload apps" setting of Windows was given its former value back.'

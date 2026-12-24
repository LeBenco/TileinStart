# Shared by the runners of this folder: a PowerShell Direct session to a Hyper-V test machine, and
# a program run on the desktop of the user signed in there.
#
# The guest is reached with the credential stored for it on this host (a PSCredential saved with
# Export-Clixml, readable by the host user who saved it only). It must be running, with that user
# signed in at the console and the desktop unlocked.

function Open-TestGuest {
    param([string]$Name, [string]$CredentialRoot)
    $credential = Import-Clixml -LiteralPath (Join-Path $CredentialRoot "$Name\guest-credential.xml")
    $session = New-PSSession -VMId (Get-VM -Name $Name).Id -Credential $credential
    try {
        Invoke-Command -Session $session -ScriptBlock {
            $ErrorActionPreference = 'Stop'
            $me = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
            $shell = @(Get-CimInstance Win32_Process -Filter "Name='explorer.exe'" | Where-Object {
                (Invoke-CimMethod -InputObject $_ -MethodName GetOwnerSid).Sid -eq $me })
            if ($shell.Count -eq 0) { throw 'No interactive session for the test user: sign in at the console of the machine.' }
        }
    } catch {
        Remove-PSSession $session
        throw
    }
    $session
}

# Runs a program on the desktop of the signed-in user, as that user: a process started through
# the session itself has no desktop to show a window on. Waits for the file that says the program
# has finished. True when that file came in time.
function Invoke-OnGuestDesktop {
    param($Session, [string]$Task, [string]$Execute, [string]$Argument, [string]$WorkingDirectory, [string]$DoneFile, [int]$TimeoutSeconds)
    Invoke-Command -Session $Session -ArgumentList $Task, $Execute, $Argument, $WorkingDirectory, $DoneFile, $TimeoutSeconds -ScriptBlock {
        param($task, $execute, $argument, $directory, $doneFile, $timeout)
        $ErrorActionPreference = 'Stop'
        $action = New-ScheduledTaskAction -Execute $execute -Argument $argument -WorkingDirectory $directory
        $principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive -RunLevel Limited
        Register-ScheduledTask -TaskName $task -Action $action -Principal $principal | Out-Null
        try {
            Start-ScheduledTask -TaskName $task
            $until = [DateTime]::UtcNow.AddSeconds($timeout)
            while (!(Test-Path -LiteralPath $doneFile) -and [DateTime]::UtcNow -lt $until) { Start-Sleep -Milliseconds 500 }
            $done = Test-Path -LiteralPath $doneFile
            if ($done) { Start-Sleep -Seconds 1 }
            $done
        } finally {
            Unregister-ScheduledTask -TaskName $task -Confirm:$false
        }
    }
}

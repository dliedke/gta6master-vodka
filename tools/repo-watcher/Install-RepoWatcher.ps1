# Installs (or removes) the gta6trainer PR and issue watchers as two Windows scheduled tasks.
# See docs/repo-watcher.md.
#
#   .\Install-RepoWatcher.ps1              # install / update, poll every 10 minutes
#   .\Install-RepoWatcher.ps1 -Minutes 15  # different interval
#   .\Install-RepoWatcher.ps1 -Uninstall   # remove both tasks (keeps logs and state)
#   .\Install-RepoWatcher.ps1 -SetupEmail you@gmail.com   # email every PR / issue outcome
#   .\Install-RepoWatcher.ps1 -Wsl         # run claude and gh inside the default WSL distro
#   .\Install-RepoWatcher.ps1 -SetupEmail you@example.com -Outlook   # send through classic Outlook (SMTP blocked)
#   .\Install-RepoWatcher.ps1 -ShutdownWhenDone   # shut Windows down once a run leaves nothing waiting
#
# -SetupEmail asks for a Gmail app password (https://myaccount.google.com/apppasswords, needs
# 2-step verification), stores it DPAPI-encrypted in the install folder and sends a test email.
# Run it in a normal PowerShell window: it reads the password from the keyboard.
#
# The scripts are copied out of the repo on purpose: the tasks run the copy in
# %USERPROFILE%\.claude\repo-watcher-gta6trainer, so a merged PR can't change what the unattended agent runs.
# Re-run this script after editing the files in tools/repo-watcher.

param(
    [string]$Repo    = 'dliedke/gta6trainer',
    [string]$RepoDir = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path,
    [int]$Minutes    = 10,
    [switch]$Uninstall,
    [string]$SetupEmail,
    [switch]$Outlook,
    [switch]$Wsl,
    [switch]$ShutdownWhenDone
)

$ErrorActionPreference = 'Stop'

$InstallDir = Join-Path $env:USERPROFILE '.claude\repo-watcher-gta6trainer'
$Tasks = [ordered]@{ pr = 'gta6trainer PR Watcher'; issue = 'gta6trainer Issue Watcher' }

# Installs from before the project was renamed. Their tasks go away, so that nothing runs twice, and
# their folder is taken over: it knows which PRs and issues are handled, and the email setup.
$OldInstallDir = Join-Path $env:USERPROFILE '.claude\repo-watcher-gta6master-vodka'
$OldTasks = 'gta6master-vodka PR Watcher', 'gta6master-vodka Issue Watcher'
foreach ($name in $OldTasks) {
    $old = Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
    if (-not $old) { continue }
    if ($old.State -eq 'Running') { throw "The task '$name' is running. Run this again when it is done." }
    Unregister-ScheduledTask -TaskName $name -Confirm:$false
}
if ((Test-Path $OldInstallDir) -and -not (Test-Path $InstallDir)) { Move-Item $OldInstallDir $InstallDir }

if ($Uninstall) {
    foreach ($name in $Tasks.Values) {
        Unregister-ScheduledTask -TaskName $name -Confirm:$false -ErrorAction SilentlyContinue
    }
    Write-Host "Removed both tasks. Logs and state are still in $InstallDir."
    return
}

if ($SetupEmail) {
    New-Item -ItemType Directory -Force $InstallDir | Out-Null
    Copy-Item (Join-Path $PSScriptRoot 'Notify.ps1') $InstallDir -Force
    . (Join-Path $InstallDir 'Notify.ps1')
    if ($Outlook) {
        @{ To = $SetupEmail; Transport = 'outlook' } | ConvertTo-Json | Set-Content (Join-Path $InstallDir 'email.json') -Encoding utf8
    } else {
        $password = Read-Host "Gmail app password for $SetupEmail" -AsSecureString
        New-Object System.Management.Automation.PSCredential($SetupEmail, $password) |
            Export-Clixml (Join-Path $InstallDir 'email-credential.xml')
        @{ To = $SetupEmail; From = $SetupEmail } | ConvertTo-Json | Set-Content (Join-Path $InstallDir 'email.json') -Encoding utf8
    }
    Send-WatcherMail (Get-WatcherMailConfig $InstallDir) '[gta6trainer] Repo watcher email test' `
        'Email notifications are set up. You will get one email per watcher run with the outcome of each PR or issue (merged, fixed and released, answered, rejected, deferred, failed, ...).'
    Write-Host "Test email sent to $SetupEmail. To turn emails off, delete email.json in $InstallDir."
    return
}

if ($Wsl) {
    # Login shell, so ~/.local/bin (the Claude Code installer's target) is on PATH.
    $claude = (& wsl.exe -e bash -lc 'command -v claude' | Out-String).Trim()
    if (-not $claude) { throw 'claude was not found in WSL. Install Claude Code in your default WSL distro first.' }
    & wsl.exe -e bash -lc 'command -v gh' *> $null
    if ($LASTEXITCODE -ne 0) { throw 'gh (GitHub CLI) was not found in WSL.' }
    & wsl.exe -e gh auth status *> $null
    if ($LASTEXITCODE -ne 0) { throw 'gh is not logged in inside WSL. Run "gh auth login" in WSL first.' }
} else {
    $claude = (Get-Command claude -ErrorAction SilentlyContinue).Source
    if (-not $claude) { throw 'claude was not found on PATH. Install Claude Code first.' }
    if (-not (Get-Command gh -ErrorAction SilentlyContinue)) { throw 'gh (GitHub CLI) was not found on PATH.' }
    & gh auth status *> $null
    if ($LASTEXITCODE -ne 0) { throw 'gh is not logged in. Run "gh auth login" first.' }
}

New-Item -ItemType Directory -Force $InstallDir | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'Watch-Repo.ps1'), (Join-Path $PSScriptRoot 'Run-Claude.ps1'), (Join-Path $PSScriptRoot 'Notify.ps1'), (Join-Path $PSScriptRoot 'prompt-*.md'), (Join-Path $PSScriptRoot 'run-claude-wsl.sh'), (Join-Path $PSScriptRoot 'Show-RepoWatcher.ps1'), (Join-Path $PSScriptRoot 'Request-Game.ps1') $InstallDir -Force

$script = Join-Path $InstallDir 'Watch-Repo.ps1'
$offset = 1
foreach ($kind in $Tasks.Keys) {
    # conhost --headless keeps a console (the cmake/vcvars builds and tests need one) without flashing a window.
    $arguments = "--headless powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$script`" " +
                 "-Kind $kind -Repo $Repo -RepoDir `"$RepoDir`" -Claude `"$claude`"" + $(if ($Wsl) { ' -Wsl' }) + $(if ($ShutdownWhenDone) { ' -ShutdownWhenDone' })
    $action    = New-ScheduledTaskAction -Execute 'conhost.exe' -Argument $arguments -WorkingDirectory $InstallDir
    # Stagger the two tasks so they don't fight over the shared lock on the same tick.
    $trigger   = New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes($offset) `
                     -RepetitionInterval (New-TimeSpan -Minutes $Minutes)
    $settings  = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -StartWhenAvailable `
                     -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Hours 3)
    # Interactive logon: runs only while you're signed in, with your gh and git credentials.
    $principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
    Register-ScheduledTask -TaskName $Tasks[$kind] -Action $action -Trigger $trigger -Settings $settings `
        -Principal $principal -Force `
        -Description "Checks for open ${kind}s with gh (no tokens); starts Claude Code (Opus, high effort) only when there is work. Installed from $PSScriptRoot." |
        Out-Null
    $offset += [math]::Max(1, [int]($Minutes / 2))
}

Write-Host "Installed to $InstallDir"
Write-Host "  repo:   $Repo ($RepoDir)"
Write-Host "  claude: $claude$(if ($Wsl) { ' (WSL)' })"
Write-Host "  tasks:  $($Tasks.Values -join ', ') - every $Minutes minutes"
Write-Host "  log:    $(Join-Path $InstallDir 'logs\watcher.log')"
Write-Host "  status: $(Join-Path $InstallDir 'Show-RepoWatcher.ps1') (live view of every check)"
Write-Host "  shutdown: $(if ($ShutdownWhenDone) { 'after a run that leaves no PR or issue waiting (5-minute warning, cancel with shutdown /a)' } else { 'off (install with -ShutdownWhenDone)' })"
Write-Host "  email:  $(if (Test-Path (Join-Path $InstallDir 'email.json')) { 'on' } else { 'off (run with -SetupEmail you@gmail.com)' })"

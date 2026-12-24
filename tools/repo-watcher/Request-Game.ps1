# Asks the maintainer to open the game so the unattended agent can test a change in game.
# Called by Claude during a repo watcher run (see docs/repo-watcher.md):
#   Request-Game.ps1 -Item "#12" -Reason "check that Pause game clock no longer crashes"
#
# If a runner (vodka.exe, tequila.exe, larp.exe, victory.exe) is already running, prints its PIDs and exits 0
# at once. Otherwise it emails the maintainer (if email is set up), plays a sound and shows a
# topmost window, then waits until they click "Game is ready" once a runner is running and Story
# Mode is loaded.
#   exit 0  game ready; prints "PID <pid> <name>" per runner
#   exit 1  the maintainer clicked "Not now" or closed the window
#   exit 2  no answer within -TimeoutMinutes (kept under the agent's 10-minute tool limit); call
#           again with -Retry to keep waiting without a second email
# Keep this file ASCII: Windows PowerShell reads BOM-less files as ANSI.

param(
    [string]$Item = 'a GitHub item',
    [string]$Reason = 'an in-game test',
    [ValidateRange(1, 60)][int]$TimeoutMinutes = 9,
    [switch]$Retry
)

$ErrorActionPreference = 'Stop'
$Runners = 'vodka', 'tequila', 'larp', 'victory'

function Get-Runners { @(Get-Process -Name $Runners -ErrorAction SilentlyContinue) }

function Write-Runners {
    foreach ($p in Get-Runners) { Write-Output ("PID {0} {1}.exe" -f $p.Id, $p.ProcessName) }
}

if ((Get-Runners).Count -gt 0) {
    Write-Output 'The game is already running.'
    Write-Runners
    exit 0
}

if (-not $Retry) {
    try {
        . (Join-Path $PSScriptRoot 'Notify.ps1')
        $config = Get-WatcherMailConfig $PSScriptRoot
        if ($config) {
            Send-WatcherMail $config "[gta6master-vodka] Claude needs the game open ($Item)" (
                "The repo watcher is working on $Item and wants to test it in game: $Reason`n`n" +
                "Start the game from vodka-launcher, load into Story Mode and click 'Game is ready' in the " +
                "window on the PC. It waits about $TimeoutMinutes minutes per request, then continues " +
                "without the in-game test.")
        }
    } catch {
        Write-Output "Email failed: $($_.Exception.Message)"
    }
}

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()
[System.Media.SystemSounds]::Exclamation.Play()

$deadline = (Get-Date).AddMinutes($TimeoutMinutes)

$form = New-Object Windows.Forms.Form
$form.Text = 'Claude repo watcher (gta6master-vodka) - game needed'
$form.TopMost = $true
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'FixedDialog'
$form.MaximizeBox = $false
$form.MinimizeBox = $false
$form.AutoScaleMode = 'Dpi'
$form.ClientSize = New-Object Drawing.Size(560, 250)
$form.Font = New-Object Drawing.Font('Segoe UI', 10)
$form.Tag = 'declined'

$message = New-Object Windows.Forms.Label
$message.Location = New-Object Drawing.Point(16, 14)
$message.Size = New-Object Drawing.Size(528, 150)
$message.Text = "Claude is working on $Item and needs the game to test it:`n$Reason`n`n" +
                "1. Start the game from vodka-launcher.`n" +
                "2. Load into Story Mode.`n" +
                "3. Click 'Game is ready'.`n`n" +
                "Claude does not save your game and undoes what it changes."
$form.Controls.Add($message)

$status = New-Object Windows.Forms.Label
$status.Location = New-Object Drawing.Point(16, 170)
$status.Size = New-Object Drawing.Size(528, 22)
$status.ForeColor = [Drawing.Color]::DimGray
$form.Controls.Add($status)

$ready = New-Object Windows.Forms.Button
$ready.Text = 'Game is ready'
$ready.Location = New-Object Drawing.Point(300, 204)
$ready.Size = New-Object Drawing.Size(130, 32)
$ready.Enabled = $false
$ready.Add_Click({ $form.Tag = 'ready'; $form.Close() })
$form.Controls.Add($ready)

$decline = New-Object Windows.Forms.Button
$decline.Text = 'Not now'
$decline.Location = New-Object Drawing.Point(440, 204)
$decline.Size = New-Object Drawing.Size(104, 32)
$decline.Add_Click({ $form.Tag = 'declined'; $form.Close() })
$form.Controls.Add($decline)

$update = {
    $left = [math]::Max(0, [int][math]::Ceiling(($deadline - (Get-Date)).TotalMinutes))
    if ((Get-Date) -ge $deadline) { $form.Tag = 'timeout'; $form.Close(); return }
    $running = Get-Runners
    $ready.Enabled = $running.Count -gt 0
    $status.Text = if ($running.Count -gt 0) {
        "Game running ($($running[0].ProcessName).exe). Click 'Game is ready' once Story Mode is loaded. ($left min left)"
    } else {
        "Waiting for vodka.exe ... ($left min left)"
    }
}
$timer = New-Object Windows.Forms.Timer
$timer.Interval = 2000
$timer.Add_Tick($update)
$form.Add_Shown({ & $update; $form.Activate(); $timer.Start() })

[void]$form.ShowDialog()
$timer.Stop()
$result = $form.Tag
$form.Dispose()

switch ($result) {
    'ready' {
        Write-Output 'The maintainer confirmed the game is ready.'
        Write-Runners
        exit 0
    }
    'timeout' {
        if ((Get-Runners).Count -gt 0) {
            Write-Output 'No answer yet, but the game is running now (Story Mode not confirmed).'
            Write-Runners
        } else {
            Write-Output 'No answer yet and the game is not running.'
        }
        exit 2
    }
    default {
        Write-Output 'The maintainer declined: no in-game test now.'
        exit 1
    }
}

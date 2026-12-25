# Brings the copy on git.gtahub.st up to date with GitHub (see CLAUDE.md -> Second repository).
#
#   .\tools\sync-gtahub.ps1                        # main, the tags and the latest GitHub release
#   .\tools\sync-gtahub.ps1 -Tag 2026-12-22.7      # the same with another release
#   .\tools\sync-gtahub.ps1 -NoRelease             # only main and the tags
#
# Safe to run again: what is already there is left alone and only checked, except release notes that
# were changed on GitHub, which are copied again. It never forces a push
# and never deletes anything. The login is the one Git Credential Manager keeps for the host (the
# first "git push gtahub" asks for it); it is only sent to that host and never printed.
#
# The loader installs a package it found through the mirror only with its signature (the .sig asset,
# made by release.ps1), so that is checked too.
#
# Works in Windows PowerShell 5.1 and PowerShell 7. Keep this file ASCII.

param(
    [string]$Tag,
    [switch]$NoRelease,
    [string]$Repo = 'dliedke/gta6trainer'
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$Utf8 = New-Object Text.UTF8Encoding $false
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$HostName = 'git.gtahub.st'
$Api = "https://$HostName/api/v1/repos/$Repo"

function Invoke-Git([string[]]$arguments) {
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'  # git reports progress on stderr
    try { $output = & git -C $Root @arguments 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $previous }
    if ($LASTEXITCODE -ne 0) { throw "git $($arguments -join ' ') failed: $($output -join "`n")" }
    $output
}

if (@(Invoke-Git @('remote')) -notcontains 'gtahub') {
    Invoke-Git @('remote', 'add', 'gtahub', "https://$HostName/$Repo.git") | Out-Null
}
Invoke-Git @('fetch', '--tags', 'origin') | Out-Null
Invoke-Git @('push', 'gtahub', 'origin/main:refs/heads/main') | Out-Null
Invoke-Git @('push', 'gtahub', '--tags') | Out-Null
$source = (Invoke-Git @('ls-remote', 'origin', 'refs/heads/main', 'refs/tags/*')) -join "`n"
$copy = (Invoke-Git @('ls-remote', 'gtahub', 'refs/heads/main', 'refs/tags/*')) -join "`n"
if ($source -ne $copy) { throw 'main or the tags still differ between origin and gtahub.' }
Write-Host "main and the tags are the same on both ($(($source -split "`n").Count) refs)."
if ($NoRelease) { return }

$view = @('release', 'view')
if ($Tag) { $view += $Tag }
$json = & gh @view --repo $Repo --json tagName,name,body,isPrerelease,isDraft,assets
if ($LASTEXITCODE -ne 0) { throw 'The GitHub release could not be read.' }
$release = ($json -join "`n") | ConvertFrom-Json
if ($release.isDraft) { throw "$($release.tagName) is a draft on GitHub." }

$login = @{}
"protocol=https`nhost=$HostName`n`n" | & git credential fill | ForEach-Object {
    $key, $value = $_ -split '=', 2
    $login[$key] = $value
}
if (-not $login['password']) { throw "No login for $HostName. Run: git push gtahub main" }
$pair = [Convert]::ToBase64String($Utf8.GetBytes("$($login['username']):$($login['password'])"))
$headers = @{ Authorization = "Basic $pair"; Accept = 'application/json' }

$target = $null
try { $target = Invoke-RestMethod -Uri "$Api/releases/tags/$($release.tagName)" -Headers $headers }
catch { if ([int]$_.Exception.Response.StatusCode -ne 404) { throw } }
if (-not $target) {
    $body = @{ tag_name = $release.tagName; name = $release.name; body = $release.body
        prerelease = [bool]$release.isPrerelease; draft = $false } | ConvertTo-Json
    $target = Invoke-RestMethod -Method Post -Uri "$Api/releases" -Headers $headers `
        -ContentType 'application/json; charset=utf-8' -Body $Utf8.GetBytes($body)
    Write-Host "Created release $($release.tagName)."
} elseif ("$($target.body)".Replace("`r`n", "`n").Trim() -ne "$($release.body)".Replace("`r`n", "`n").Trim()) {
    $target = Invoke-RestMethod -Method Patch -Uri "$Api/releases/$($target.id)" -Headers $headers `
        -ContentType 'application/json; charset=utf-8' -Body $Utf8.GetBytes((@{ body = $release.body } | ConvertTo-Json))
    Write-Host "Updated the notes of $($release.tagName)."
}

$packageName = 'gta6trainer-x64.zip'
$work = Join-Path ([IO.Path]::GetTempPath()) ("gtahub-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $work | Out-Null
try {
    foreach ($asset in $release.assets) {
        $file = Join-Path $work $asset.name
        & gh release download $release.tagName --repo $Repo --pattern $asset.name --dir $work
        if ($LASTEXITCODE -ne 0) { throw "$($asset.name) could not be downloaded from GitHub." }
        $hash = (Get-FileHash $file -Algorithm SHA256).Hash
        if ($asset.digest -and $asset.digest -ne "sha256:$hash") { throw "$($asset.name) does not match GitHub's digest." }
        $there = $target.assets | Where-Object { $_.name -eq $asset.name } | Select-Object -First 1
        if (-not $there) {
            $name = [Uri]::EscapeDataString($asset.name)
            $there = Invoke-RestMethod -Method Post -Uri "$Api/releases/$($target.id)/assets?name=$name" `
                -Headers $headers -ContentType 'application/octet-stream' -InFile $file
        }
        # Without the login, as a visitor gets it.
        $check = "$file.check"
        Invoke-WebRequest -UseBasicParsing -OutFile $check `
            -Uri "https://$HostName/$Repo/releases/download/$($release.tagName)/$($asset.name)"
        if ((Get-FileHash $check -Algorithm SHA256).Hash -ne $hash) { throw "$($asset.name) differs on $HostName." }
        Write-Host "$($asset.name): the same on both (SHA-256 $hash)."
    }
    if (Test-Path (Join-Path $work "$packageName.sig")) {
        & (Join-Path $PSScriptRoot 'sign-package.ps1') -Verify -Tag $release.tagName -Package (Join-Path $work $packageName)
    } else {
        Write-Warning "$($release.tagName) has no $packageName.sig: the loader will not install it from $HostName."
    }
} finally { Remove-Item -Recurse -Force $work }
Write-Host "https://$HostName/$Repo/releases/tag/$($release.tagName)"

# Builds and publishes a gta6trainer release (see CLAUDE.md -> Release workflow).
#
#   .\tools\release.ps1 -Prepare                   # set the next free date tag and the next version name
#   .\tools\release.ps1 -NotesFile whats-new.md    # build, test, package and publish that tag
#   .\tools\release.ps1 -DryRun                    # build, test and package only (no GitHub release)
#   .\tools\release.ps1 -InstallLocal              # build build\ci and install it into build\install
#
# A release has a tag and a name in src\updater.hpp. The tag (updater::current_version) is a date,
# because older loaders only understand dates; players see the name (updater::version_name: v0.3,
# v0.4, ...), which is also the release's title. For another step (v1.0), edit it after -Prepare.
#
# Typical flow: -Prepare, commit the change together with the version bump, push to main, then run
# it with -NotesFile. Publishing refuses to run unless the tree is clean, on main, and HEAD is
# exactly origin/main, so the release always matches a pushed commit.
#
# -NotesFile holds the "What's new" bullets, one top-level bullet per change, each starting with a
# short bold summary: "- **Short summary** (Tab). Details...". The loader's update prompt shows
# those bold leads. The rest of the release notes (intro, Install, Changes from upstream) is taken
# from the latest release, with its "## What's new" section replaced. The section with the ZIP's
# SHA-256 and how to check it is written anew for each release (tools\release-checksum.ps1).
#
# Publishing signs the ZIP with tools\sign-package.ps1 and uploads the signature next to it. The key
# exists only in the maintainer's Windows profile (see CLAUDE.md -> Signed releases).
#
# -InstallLocal is for the maintainer's own copy and for in-game tests: the loader often runs from
# build\install and its DLL is injected into the game, which locks the files. It closes that loader
# (which unloads the DLL from the games it injected), detaches the DLL from any other runner, installs,
# and starts the loader again if it was running.
#
# Works in Windows PowerShell 5.1 and PowerShell 7. Keep this file ASCII.

param(
    [switch]$Prepare,
    [string]$NotesFile,
    [switch]$DryRun,
    [switch]$SkipTests,
    [switch]$InstallLocal,
    [string]$Repo = 'dliedke/gta6trainer'
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$Utf8 = New-Object Text.UTF8Encoding $false

$Root        = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$UpdaterHpp  = Join-Path $Root 'src\updater.hpp'
$CiDir       = Join-Path $Root 'build\ci'
$TestDir     = Join-Path $Root 'build\test'
$ZipPath     = Join-Path $Root 'build\gta6trainer-x64.zip'
$SignScript  = Join-Path $PSScriptRoot 'sign-package.ps1'
. (Join-Path $PSScriptRoot 'release-checksum.ps1')
$Generator   = 'Visual Studio 18 2026'
$VersionRx   = 'current_version\[\] = L"([^"]*)"'
$NameRx      = 'version_name\[\] = L"v(\d+)\.(\d+)"'

# Same list as $packageFiles in .github/workflows/build.yml. The Chinese readme name is built
# from code points so this file stays ASCII (Windows PowerShell reads BOM-less files as ANSI).
$ReadmeZh = (-join [char[]](0x4F7F, 0x7528, 0x8BF4, 0x660E)) + '.txt'
$PackageFiles = @(
    'gta6trainer.exe', 'gta6trainer-cli.exe', 'gta6trainer.dll',
    $ReadmeZh, 'README.md',
    'docs/README.zh-CN.md', 'docs/README.de.md', 'docs/README.fr.md', 'docs/README.es.md',
    'docs/README.it.md', 'docs/README.pt-BR.md', 'docs/README.nl.md', 'docs/README.ja.md',
    'docs/README.ar.md', 'docs/lua-scripting.md', 'docs/lua-scripting.zh-CN.md',
    'LICENSE', 'LICENSE-Dear-ImGui.txt', 'LICENSE-MinHook.txt', 'LICENSE-Lua-5.4.txt', 'LICENSE-Kerosene.txt',
    'examples/quick_actions.lua', 'examples/native_invoke.lua', 'examples/position_probe.lua',
    'examples/trainer_options.lua'
)

function Write-Step([string]$text) { Write-Host "`n== $text" -ForegroundColor Cyan }

# Runs a native tool and returns its output as text. Throws on a non-zero exit code unless
# -AllowFail is given; $LASTEXITCODE is left for the caller. EAP is relaxed here because Windows
# PowerShell turns redirected stderr of native tools into terminating errors under 'Stop'.
function Invoke-Tool {
    param([Parameter(Mandatory)][string]$Exe, [string[]]$Arguments = @(), [switch]$AllowFail)
    $ErrorActionPreference = 'Continue'
    $out = (& $Exe @Arguments 2>&1 | ForEach-Object { "$_" }) -join "`n"
    if ($LASTEXITCODE -ne 0 -and -not $AllowFail) {
        throw "$Exe $($Arguments -join ' ') failed with exit code ${LASTEXITCODE}:`n$out"
    }
    $out
}

function Get-VcVars {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $path = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
        if ($path) {
            $candidate = Join-Path $path 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) { return $candidate }
        }
    }
    $fallback = 'C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path $fallback) { return $fallback }
    throw 'vcvars64.bat was not found. Install Visual Studio with the C++ workload.'
}

# cmake and ctest are not on PATH: run them through vcvars from a temporary batch file, which
# avoids cmd.exe quoting problems. Output streams to the console.
function Invoke-VsCommand([string]$command) {
    $bat = Join-Path $env:TEMP ("gta6master-release-{0}.cmd" -f [guid]::NewGuid().ToString('N'))
    $text = "@echo off`r`ncall `"$script:VcVars`" >nul 2>nul`r`n$command`r`nexit /b %ERRORLEVEL%`r`n"
    [IO.File]::WriteAllText($bat, $text, [Text.Encoding]::ASCII)
    try {
        Push-Location $Root
        & cmd.exe /d /c $bat | Out-Host
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
        Remove-Item $bat -Force -ErrorAction SilentlyContinue
    }
    if ($code -ne 0) { throw "Command failed with exit code ${code}: $command" }
}

function Get-CurrentVersion {
    $text = [IO.File]::ReadAllText($UpdaterHpp)
    $m = [regex]::Match($text, $VersionRx)
    if (-not $m.Success) { throw "updater::current_version was not found in $UpdaterHpp" }
    $m.Groups[1].Value
}

function Get-VersionName {
    $m = [regex]::Match([IO.File]::ReadAllText($UpdaterHpp), $NameRx)
    if (-not $m.Success) { throw "updater::version_name (like v0.3) was not found in $UpdaterHpp" }
    "v$($m.Groups[1].Value).$($m.Groups[2].Value)"
}

function Get-ReleasedTags {
    $json = Invoke-Tool gh @('release', 'list', '--repo', $Repo, '--limit', '200', '--json', 'tagName')
    $tags = @{}
    foreach ($r in @($json | ConvertFrom-Json)) { if ($r.tagName) { $tags[$r.tagName] = $true } }
    foreach ($line in ((Invoke-Tool git @('-C', $Root, 'ls-remote', '--tags', 'origin')) -split "`n")) {
        if ($line -match 'refs/tags/([^\^\s]+)') { $tags[$Matches[1]] = $true }
    }
    $tags
}

# --- -Prepare: pick the tag ------------------------------------------------------------------
if ($Prepare) {
    $today    = Get-Date -Format 'yyyy-MM-dd'
    $released = Get-ReleasedTags
    $current  = Get-CurrentVersion
    # Re-running -Prepare before publishing keeps the tag it already picked.
    if (($current -eq $today -or $current -like "$today.*") -and -not $released.ContainsKey($current)) {
        $tag = $current
    } else {
        $tag = $today
        $n = 1
        while ($released.ContainsKey($tag)) { $n++; $tag = "$today.$n" }
    }
    if ($tag -ne $current) {
        $text = [IO.File]::ReadAllText($UpdaterHpp)
        $text = [regex]::Replace($text, $VersionRx, "current_version[] = L`"$tag`"")
        # A name that was prepared but never published is still free.
        $name = Get-VersionName
        if ($released.ContainsKey($current)) {
            $major, $minor = $name.Substring(1) -split '\.'
            $name = "v$major.$([int]$minor + 1)"
            $text = [regex]::Replace($text, $NameRx, "version_name[] = L`"$name`"")
        }
        [IO.File]::WriteAllText($UpdaterHpp, $text, $Utf8)
        Write-Host "updater::current_version: $current -> $tag" -ForegroundColor Green
    } else {
        Write-Host "updater::current_version is already $tag" -ForegroundColor Green
    }
    Write-Host "Players see it as $(Get-VersionName)." -ForegroundColor Green
    Write-Output $tag
    return
}

# --- -InstallLocal: update build\install --------------------------------------------------------
if ($InstallLocal) {
    $script:VcVars = Get-VcVars
    $installDir = Join-Path $Root 'build\install'
    $loaderPath = Join-Path $installDir 'gta6trainer.exe'
    $cliPath    = Join-Path $installDir 'gta6trainer-cli.exe'

    Write-Step 'Building Release in build\ci'
    if (-not (Test-Path (Join-Path $CiDir 'CMakeCache.txt'))) {
        Invoke-VsCommand "cmake -S . -B build/ci -G `"$Generator`" -A x64 -DBUILD_TESTING=OFF"
    }
    Invoke-VsCommand 'cmake --build build/ci --config Release --parallel'

    Write-Step 'Unloading the trainer that runs from build\install'
    $loaders = @(Get-Process -Name gta6trainer -ErrorAction SilentlyContinue | Where-Object {
        try { $_.Path -eq $loaderPath } catch { $false }
    })
    foreach ($p in $loaders) {
        # WM_CLOSE: the loader unloads the DLL from every game it injected, then exits.
        [void]$p.CloseMainWindow()
        if (-not $p.WaitForExit(30000)) { Stop-Process -Id $p.Id -Force; Write-Host "Killed loader PID $($p.Id)." }
        else { Write-Host "Closed loader PID $($p.Id)." }
    }
    if (Test-Path $cliPath) {
        foreach ($runner in @(Get-Process -Name vodka, tequila, larp, victory -ErrorAction SilentlyContinue)) {
            # Fails harmlessly ("not loaded") when this copy of the DLL isn't injected there.
            $out = Invoke-Tool $cliPath @('detach', "$($runner.Id)") -AllowFail
            Write-Host "$($runner.ProcessName) PID $($runner.Id): $($out.Trim())"
        }
    }

    Write-Step 'Installing into build\install'
    Invoke-VsCommand "cmake --install build/ci --config Release --prefix `"$installDir`""
    $version = Get-CurrentVersion
    Write-Host "Installed $(Get-VersionName) ($version) into $installDir" -ForegroundColor Green
    if ($loaders.Count -gt 0) {
        Start-Process -FilePath $loaderPath -WorkingDirectory $installDir
        Write-Host 'Started the loader again.' -ForegroundColor Green
    }
    return
}

# --- Publish / dry run ---------------------------------------------------------------------
$tag = Get-CurrentVersion
if ($tag -notmatch '^\d{4}-\d{2}-\d{2}(\.\d+)?$') { throw "updater::current_version '$tag' is not a date tag." }
$name = Get-VersionName
$title = "GTA VI Trainer $name"

$notes = $null
if (-not $DryRun) {
    if (-not $NotesFile) { throw 'Publishing needs -NotesFile with the "What''s new" bullets (or use -DryRun).' }
    $bullets = [IO.File]::ReadAllText((Resolve-Path $NotesFile).Path).Replace("`r`n", "`n").Trim()
    $bullets = [regex]::Replace($bullets, "^##\s+What's new\s*\n", '').Trim()
    $top = @($bullets -split "`n" | Where-Object { $_ -match '^[-*] ' })
    if ($top.Count -eq 0) { throw 'The notes file has no top-level "- " bullets.' }
    foreach ($b in $top) {
        if ($b -notmatch '^[-*] \*\*[^*]+\*\*') { throw "Every top-level bullet must start with a **bold** summary: $b" }
    }

    Write-Step "Checking that $tag can be published"
    $branch = (Invoke-Tool git @('-C', $Root, 'rev-parse', '--abbrev-ref', 'HEAD')).Trim()
    if ($branch -ne 'main') { throw "Releases are made from main, not '$branch'." }
    $dirty = (Invoke-Tool git @('-C', $Root, 'status', '--porcelain')).Trim()
    if ($dirty) { throw "The working tree has uncommitted changes:`n$dirty" }
    Invoke-Tool git @('-C', $Root, 'fetch', 'origin', 'main') | Out-Null
    $head   = (Invoke-Tool git @('-C', $Root, 'rev-parse', 'HEAD')).Trim()
    $remote = (Invoke-Tool git @('-C', $Root, 'rev-parse', 'origin/main')).Trim()
    if ($head -ne $remote) { throw "HEAD ($head) is not origin/main ($remote). Push (or pull) first." }
    if ((Get-ReleasedTags).ContainsKey($tag)) {
        throw "Tag $tag is already released. Run with -Prepare to pick the next tag, then commit and push."
    }
    $titles = Invoke-Tool gh @('release', 'list', '--repo', $Repo, '--limit', '200', '--json', 'name') | ConvertFrom-Json
    if (@($titles | ForEach-Object { $_.name }) -contains $title) {
        throw "'$title' is already released. Raise updater::version_name, then commit and push."
    }
    & $SignScript -Check

    # Keep the intro, Install and Changes from upstream of the latest release; replace What's new.
    $previous = (Invoke-Tool gh @('release', 'view', '--repo', $Repo, '--json', 'body', '-q', '.body')).Replace("`r`n", "`n")
    $section = "## What's new`n$bullets`n`n"
    $rx = [regex]"(?ms)^## What's new\s*\n.*?(?=^## |\z)"
    if ($rx.IsMatch($previous)) {
        $notes = $rx.Replace($previous, $section.Replace('$', '$$'), 1)
    } elseif ($previous -match '(?m)^## ') {
        $notes = ([regex]'(?m)^## ').Replace($previous, $section.Replace('$', '$$') + '## ', 1)
    } else {
        $notes = $previous.TrimEnd() + "`n`n" + $section
    }
}

$script:VcVars = Get-VcVars

Write-Step "Building Release $name ($tag) in build\ci"
if (-not (Test-Path (Join-Path $CiDir 'CMakeCache.txt'))) {
    Invoke-VsCommand "cmake -S . -B build/ci -G `"$Generator`" -A x64 -DBUILD_TESTING=OFF"
}
Invoke-VsCommand 'cmake --build build/ci --config Release --parallel'

if (-not $SkipTests) {
    Write-Step 'Building and running the tests in build\test'
    if (-not (Test-Path (Join-Path $TestDir 'CMakeCache.txt'))) {
        Invoke-VsCommand "cmake -S . -B build/test -G `"$Generator`" -A x64 -DBUILD_TESTING=ON"
    }
    Invoke-VsCommand 'cmake --build build/test --config Release --parallel'
    Invoke-VsCommand 'ctest --test-dir build/test -C Release --output-on-failure'
}

# A fresh prefix: the loader is often running from build\install, which locks gta6trainer.exe and
# would make "cmake --install" fail halfway and leave a stale exe in the ZIP.
Write-Step 'Installing and packaging'
$prefix = Join-Path $Root 'build\release'
if (Test-Path $prefix) {
    try { Remove-Item $prefix -Recurse -Force }
    catch { $prefix = Join-Path $Root ("build\release-{0:yyyyMMddHHmmss}" -f (Get-Date)) }
}
Invoke-VsCommand "cmake --install build/ci --config Release --prefix `"$prefix`""

foreach ($file in $PackageFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $prefix $file) -PathType Leaf)) { throw "Missing package file $file" }
}

# The loader compares updater::current_version with the latest release; a stale exe would offer
# the update forever. The literal is stored as UTF-16 in the exe.
$latin1   = [Text.Encoding]::GetEncoding(28591)
$exeText  = $latin1.GetString([IO.File]::ReadAllBytes((Join-Path $prefix 'gta6trainer.exe')))
foreach ($version in $tag, $name) {
    $needle = $latin1.GetString([Text.Encoding]::Unicode.GetBytes($version))
    if ($exeText.IndexOf($needle, [StringComparison]::Ordinal) -lt 0) {
        throw "The packaged gta6trainer.exe does not contain the version $version. Rebuild build\ci."
    }
}

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
foreach ($old in $ZipPath, "$ZipPath.sig") { if (Test-Path $old) { Remove-Item $old -Force } }
$zip = [IO.Compression.ZipFile]::Open($ZipPath, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($file in $PackageFiles) {
        $source = Join-Path $prefix ($file -replace '/', '\')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $source, $file, [IO.Compression.CompressionLevel]::Optimal)
    }
} finally {
    $zip.Dispose()
}
$archive = [IO.Compression.ZipFile]::OpenRead($ZipPath)
try {
    $entries = @($archive.Entries | ForEach-Object { $_.FullName.Replace('\', '/') })
    if (@(Compare-Object $PackageFiles $entries -CaseSensitive).Count -ne 0) { throw 'ZIP contents do not match the package file list' }
} finally {
    $archive.Dispose()
}
Write-Host "Packaged $ZipPath ($([math]::Round((Get-Item $ZipPath).Length / 1MB, 2)) MB)" -ForegroundColor Green

if ($DryRun) {
    # Not signed: only what is published gets a signature. Publishing would stop without the key.
    try { & $SignScript -Check } catch { Write-Warning "This release could not be signed: $_" }
    Write-Host "`nDry run: nothing was published." -ForegroundColor Yellow
    return
}

Write-Step "Signing and publishing $name ($tag)"
& $SignScript -Tag $tag -Package $ZipPath
$notes = Set-ReleaseChecksum -Notes $notes -Sha256 (Get-FileHash $ZipPath -Algorithm SHA256).Hash
$notesPath = Join-Path $env:TEMP ("gta6master-release-notes-{0}.md" -f [guid]::NewGuid().ToString('N'))
[IO.File]::WriteAllText($notesPath, $notes, $Utf8)
try {
    Invoke-Tool gh @('release', 'create', $tag, $ZipPath, "$ZipPath.sig", '--repo', $Repo, '--target', $head,
                     '--title', $title, '--notes-file', $notesPath) | Out-Host
} finally {
    Remove-Item $notesPath -Force -ErrorAction SilentlyContinue
}

$view = Invoke-Tool gh @('release', 'view', $tag, '--repo', $Repo, '--json', 'tagName,isDraft,assets,url') | ConvertFrom-Json
$asset = @($view.assets | Where-Object { @('gta6trainer-x64.zip', 'gta6trainer-x64.zip.sig') -contains $_.name })
if ($view.isDraft -or $asset.Count -ne 2) { throw "Release $tag was created but looks wrong (draft or missing asset): $($view.url)" }
$latest = (Invoke-Tool gh @('release', 'view', '--repo', $Repo, '--json', 'tagName', '-q', '.tagName')).Trim()
if ($latest -ne $tag) { throw "Release $tag was published, but GitHub's latest release is $latest." }
Write-Host "`nPublished $name ($tag): $($view.url)" -ForegroundColor Green

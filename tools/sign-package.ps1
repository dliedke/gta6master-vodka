# Signs a release package, so that the loader can trust an update it found on the mirror
# (see CLAUDE.md -> Signed releases). release.ps1 and sync-gtahub.ps1 call it.
#
#   .\tools\sign-package.ps1 -Tag 2026-12-23 -Package build\gta6trainer-x64.zip   # writes <package>.sig
#   .\tools\sign-package.ps1 -Tag 2026-12-23 -Package some.zip -Verify                 # needs no private key
#   .\tools\sign-package.ps1 -Check                                                    # is the key here, and the right one?
#   .\tools\sign-package.ps1 -CreateKey                                                # new key; prints its public half
#
# The private key is an ECDSA P-256 key kept by Windows (CNG) in the profile of the user who made
# it. It cannot be exported and never touches a file here. The public half is release_public_key
# in src\updater.cpp. The signature covers the tag and the SHA-256 of the package, so an old
# package cannot be passed off as a newer release. The .sig file is the signature (r, s) in hex.
#
# Works in Windows PowerShell 5.1 and PowerShell 7. Keep this file ASCII.

param(
    [string]$Tag,
    [string]$Package,
    [switch]$Verify,
    [switch]$Check,
    [switch]$CreateKey
)

$ErrorActionPreference = 'Stop'
$KeyName = 'gta6master-release-signing'
$UpdaterCpp = Join-Path $PSScriptRoot '..\src\updater.cpp'

function ConvertTo-Hex([byte[]]$bytes) { ([BitConverter]::ToString($bytes) -replace '-', '').ToLowerInvariant() }
function ConvertFrom-Hex([string]$hex) {
    $bytes = New-Object byte[] ($hex.Length / 2)
    for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = [Convert]::ToByte($hex.Substring(2 * $i, 2), 16) }
    , $bytes
}
# X and Y, without the 8-byte header of the CNG blob.
function Get-PublicHex($key) {
    $blob = $key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
    (ConvertTo-Hex $blob).Substring(16)
}
function Get-SourcePublicHex {
    $m = [regex]::Match([IO.File]::ReadAllText($UpdaterCpp), 'release_public_key\[\] =\s*"([0-9a-f]{64})"\s*"([0-9a-f]{64})"')
    if (-not $m.Success) { throw 'release_public_key was not found in src\updater.cpp.' }
    $m.Groups[1].Value + $m.Groups[2].Value
}
function Open-SigningKey {
    if (-not [Security.Cryptography.CngKey]::Exists($KeyName)) {
        throw "The release signing key '$KeyName' is not in this Windows profile. See CLAUDE.md -> Signed releases."
    }
    $key = [Security.Cryptography.CngKey]::Open($KeyName)
    if ((Get-PublicHex $key) -ne (Get-SourcePublicHex)) {
        $key.Dispose()
        throw "The signing key does not belong to release_public_key in src\updater.cpp."
    }
    $key
}

if ($CreateKey) {
    if ([Security.Cryptography.CngKey]::Exists($KeyName)) { throw "The key '$KeyName' already exists; it is not replaced." }
    $parameters = New-Object Security.Cryptography.CngKeyCreationParameters
    $parameters.ExportPolicy = [Security.Cryptography.CngExportPolicies]::None
    $parameters.KeyUsage = [Security.Cryptography.CngKeyUsages]::Signing
    $key = [Security.Cryptography.CngKey]::Create([Security.Cryptography.CngAlgorithm]::ECDsaP256, $KeyName, $parameters)
    try { $public = Get-PublicHex $key } finally { $key.Dispose() }
    Write-Host "Created '$KeyName'. Public key (X, Y) for release_public_key in src\updater.cpp:"
    Write-Output $public.Substring(0, 64) $public.Substring(64)
    return
}
if ($Check) {
    (Open-SigningKey).Dispose()
    Write-Host 'The release signing key is available and matches src\updater.cpp.'
    return
}

if ($Tag -notmatch '^\d{4}-\d{2}-\d{2}(\.\d+)?$') { throw "'$Tag' is not a date tag." }
$Package = (Resolve-Path -LiteralPath $Package).Path
$hash = (Get-FileHash -LiteralPath $Package -Algorithm SHA256).Hash.ToLowerInvariant()
# The same text as signature_valid() in src\updater.cpp. The old name stays, here and in $KeyName:
# loaders that are already installed check this text, and the key cannot be renamed.
$message = [Text.Encoding]::ASCII.GetBytes("gta6master-vodka release`n$Tag`n$hash`n")

if (-not $Verify) {
    $key = Open-SigningKey
    try {
        $ecdsa = New-Object Security.Cryptography.ECDsaCng $key
        $ecdsa.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
        $signature = $ecdsa.SignData($message)
        $ecdsa.Dispose()
    } finally { $key.Dispose() }
    [IO.File]::WriteAllText("$Package.sig", (ConvertTo-Hex $signature) + "`n", [Text.Encoding]::ASCII)
}

# Always checked with the public key the loader carries, also right after signing.
$text = [IO.File]::ReadAllText("$Package.sig").Trim()
if ($text -notmatch '^[0-9a-fA-F]{128}$') { throw "$Package.sig is not a signature." }
$blob = ConvertFrom-Hex ('4543533120000000' + (Get-SourcePublicHex))  # "ECS1", 32 bytes per coordinate
$public = [Security.Cryptography.CngKey]::Import($blob, [Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
$ecdsa = New-Object Security.Cryptography.ECDsaCng $public
$ecdsa.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
$valid = $ecdsa.VerifyData($message, (ConvertFrom-Hex $text))
$ecdsa.Dispose()
if (-not $valid) { throw "The signature of $Package is not valid for $Tag." }
Write-Host "The signature of $(Split-Path -Leaf $Package) is valid for $Tag (SHA-256 $hash)."

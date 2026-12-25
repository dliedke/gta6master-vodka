# Dot-source this file. Set-ReleaseChecksum puts the SHA-256 of the ZIP, and how to check it, into
# release notes: before "## Install", replacing the section of an earlier release. release.ps1 uses it.
#
# Works in Windows PowerShell 5.1 and PowerShell 7. Keep this file ASCII.

function Set-ReleaseChecksum {
    param([Parameter(Mandatory)][string]$Notes, [Parameter(Mandatory)][string]$Sha256)
    if ($Sha256 -notmatch '^[0-9A-Fa-f]{64}$') { throw "Not a SHA-256: $Sha256" }
    $section = @'
## Verify the download (SHA-256)
SHA-256 of `gta6trainer-x64.zip`:

```
{hash}
```

To check your copy, open PowerShell in the folder with the ZIP and run:

```powershell
(Get-FileHash .\gta6trainer-x64.zip -Algorithm SHA256).Hash -eq '{hash}'
```

`True` means your file is exactly the one published here. `False` means it is damaged or was changed: delete it and download it again from this page.


'@
    $section = $section.Replace("`r`n", "`n").Replace('{hash}', $Sha256.ToUpperInvariant())
    $text = [regex]::Replace($Notes.Replace("`r`n", "`n"), '(?ms)^## Verify the download.*?(?=^## |\z)', '')
    $install = [regex]::Match($text, '(?m)^## Install')
    if ($install.Success) { return $text.Insert($install.Index, $section) }
    return $text.TrimEnd() + "`n`n" + $section.TrimEnd() + "`n"
}

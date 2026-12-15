<#
.SYNOPSIS
Packages a Kelvaroq script-hook build of VISE for Windows x64.

.DESCRIPTION
Builds <OutDir>\VISE-Kelvaroq-<Version>-windows-x64.zip containing
vise_kelvaroq_hook.dll (the script hook exporting kelvaroq_on_title_mapped),
vise_core.dll, profiles, built-in plugins, Luau scripts, default vise.ini,
licenses, README and SHA256SUMS.txt. There is no xinput1_4.dll or
Install-VISE.cmd: Kelvaroq loads the hook and ignores game-folder proxies.
#>
[CmdletBinding()]
param(
    [string]$BuildDir = 'build',
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Release',
    [string]$OutDir = 'build/dist',
    [string]$Version = '0.5.2-kelvaroq.1'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$RepoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$BuildRoot = if ([System.IO.Path]::IsPathRooted($BuildDir)) { [System.IO.Path]::GetFullPath($BuildDir) } else { [System.IO.Path]::GetFullPath((Join-Path $RepoRoot $BuildDir)) }
$OutRoot = if ([System.IO.Path]::IsPathRooted($OutDir)) { [System.IO.Path]::GetFullPath($OutDir) } else { [System.IO.Path]::GetFullPath((Join-Path $RepoRoot $OutDir)) }
$BundleName = "VISE-Kelvaroq-$Version-windows-x64"
$BundlePrefix = $BundleName + '/'
$Utf8NoBom = [System.Text.UTF8Encoding]::new($false)

function Get-BytesSha256Hex([byte[]]$Bytes) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { return ([System.BitConverter]::ToString($sha.ComputeHash($Bytes))).Replace('-', '').ToLowerInvariant() } finally { $sha.Dispose() }
}

function Assert-PeX64Bytes([byte[]]$Bytes, [string]$Label) {
    if ($Bytes.Length -lt 64 -or [System.BitConverter]::ToUInt16($Bytes, 0) -ne 0x5A4D) { throw "$Label is missing a valid DOS (MZ) header." }
    $peOffset = [System.BitConverter]::ToInt32($Bytes, 60)
    if ($peOffset -lt 64 -or $peOffset -gt ($Bytes.Length - 26)) { throw "$Label has an invalid PE header offset." }
    if ([System.BitConverter]::ToUInt32($Bytes, $peOffset) -ne 0x00004550) { throw "$Label is missing a valid PE signature." }
    if ([System.BitConverter]::ToUInt16($Bytes, $peOffset + 4) -ne 0x8664) { throw "$Label is not an x64 PE image." }
    if ([System.BitConverter]::ToUInt16($Bytes, $peOffset + 24) -ne 0x020B) { throw "$Label is not a PE32+ image." }
}

$items = [System.Collections.Generic.List[object]]::new()
function Add-FileItem([string]$RelPath, [string]$SourcePath, [bool]$IsPeX64 = $false) {
    if ([string]::IsNullOrEmpty($SourcePath)) { $SourcePath = $null }
    $items.Add([PSCustomObject]@{ RelPath = $RelPath; SourcePath = $SourcePath; Bytes = $null; IsPeX64 = $IsPeX64 })
}
function Add-DirItems([string]$RelDir, [string]$SourceDir) {
    $files = @(Get-ChildItem -LiteralPath $SourceDir -Recurse -File | Sort-Object -Property FullName)
    if ($files.Count -eq 0) { throw "No files found under '$SourceDir'." }
    foreach ($file in $files) {
        $rel = $file.FullName.Substring((Resolve-Path -LiteralPath $SourceDir).Path.Length + 1).Replace('\', '/')
        Add-FileItem "$RelDir/$rel" $file.FullName
    }
}

Add-FileItem 'vise_kelvaroq_hook.dll' (Join-Path $BuildRoot "adapters/kelvaroq/$Config/vise_kelvaroq_hook.dll") $true
Add-FileItem 'vise_core.dll' (Join-Path $BuildRoot "core/$Config/vise_core.dll") $true
Add-FileItem 'profiles/1.0.2.1.json' (Join-Path $RepoRoot 'profiles/1.0.2.1.json')
Add-FileItem 'profiles/natives.1.0.2.1.json' (Join-Path $RepoRoot 'profiles/natives.1.0.2.1.json')
Add-FileItem 'plugins/vise-menu.asi' (Join-Path $BuildRoot "plugins/vise-menu/$Config/vise-menu.asi") $true
Add-FileItem 'plugins/vise-vfs.asi' (Join-Path $BuildRoot "plugins/vise-vfs/$Config/vise-vfs.asi") $true
Add-FileItem 'plugins/vise-mnk.asi' (Join-Path $BuildRoot "plugins/vise-mnk/$Config/vise-mnk.asi") $true
Add-FileItem 'plugins/vise-luau.asi' (Join-Path $BuildRoot "plugins/luau/$Config/vise-luau.asi") $true
Add-FileItem 'plugins/locales/README.txt' (Join-Path $RepoRoot 'plugins/vise-menu/locales/README.txt')
$optionalPlugins = @{
    'plugins/.disabled/vise-console.asi' = "plugins/vise-console/$Config/vise-console.asi"
    'plugins/.disabled/hello.asi'        = "plugins/hello-asi/$Config/hello.asi"
}
foreach ($entry in $optionalPlugins.GetEnumerator()) {
    $path = Join-Path $BuildRoot $entry.Value
    if (Test-Path -LiteralPath $path -PathType Leaf) { Add-FileItem $entry.Key $path $true }
}
Add-DirItems 'scripts/lib' (Join-Path $RepoRoot 'scripts/lib')
Add-DirItems 'scripts/examples' (Join-Path $RepoRoot 'scripts/examples')
Add-DirItems 'sdk/vscode' (Join-Path $RepoRoot 'sdk/vscode')
Add-FileItem 'sdk/luau/vise.d.luau' (Join-Path $RepoRoot 'sdk/luau/vise.d.luau')
Add-FileItem 'mods/README.txt' $null
Add-FileItem 'mods/stream/README.txt' $null
Add-FileItem 'vise.ini' $null
Add-FileItem 'README.md' (Join-Path $RepoRoot 'docs/kelvaroq.md')
Add-FileItem 'licenses/VISE.txt' (Join-Path $RepoRoot 'LICENSE')
$luauLicense = @((Join-Path $BuildRoot '_deps/vise_luau-src/LICENSE.txt'), (Join-Path $BuildRoot '_deps/vise_luau-src/LICENSE')) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
if ($null -ne $luauLicense) { Add-FileItem 'licenses/Luau.txt' $luauLicense }

foreach ($item in $items) {
    if ($item.RelPath -eq 'vise.ini') {
        $item.Bytes = $Utf8NoBom.GetBytes("[vise]`ntick_hz = 60`nlog_level = info`nenable_luau_watch = true`nenable_overlay = true`n`n[luau]`nmax_scripts = 32`n")
    } elseif ($item.RelPath -eq 'mods/README.txt') {
        $item.Bytes = $Utf8NoBom.GetBytes("Drop loose override files into subfolders matching RAGE mounts:`r`n  mods/common/data/handling.meta  ->  common:/data/handling.meta`r`n  mods/platform/data/...          ->  platform:/data/...`r`n  mods/g/common.rpf               ->  g:/common.rpf`r`n`r`nFor single-file streaming overrides and brand-new add-on assets (zero .rpf copying), drop files into mods/stream/ (see mods/stream/README.txt).`r`n")
    } elseif ($item.RelPath -eq 'mods/stream/README.txt') {
        $item.Bytes = $Utf8NoBom.GetBytes("Drop individual RAGE9 streaming files (.zft, .zdr, .ztd, .zcd, .zdd, .zbn, .zmap, .ztyp, .zmt, etc.) here or in subfolders to override stock streaming assets or register add-on assets.`r`n")
    }
}
$bundledPlugins = @($items | Where-Object { $_.RelPath -match '^plugins/[^/]+\.asi$' } | ForEach-Object { $_.RelPath } | Sort-Object)
$manifest = @(
    '{'
    '  "schema": "vise.bundle_manifest.v1",'
    "  `"version`": `"$Version`","
    '  "platform": "windows-x64",'
    '  "target_build": "1.0.2.1",'
    '  "entry_hook": "vise_kelvaroq_hook.dll",'
    '  "entry_export": "kelvaroq_on_title_mapped",'
    '  "core_library": "vise_core.dll",'
    '  "bundled_plugins": [' + (($bundledPlugins | ForEach-Object { '"' + $_ + '"' }) -join ', ') + '],'
    '  "preserved_user_files": ["vise.ini", "plugins/vise-menu-settings.json", "plugins/vise-mnk.ini", "plugins/locales/"]'
    '}'
) -join "`n"
Add-FileItem 'vise-bundle.json' $null
($items | Where-Object RelPath -eq 'vise-bundle.json').Bytes = $Utf8NoBom.GetBytes($manifest + "`n")

$prepared = [System.Collections.Generic.List[object]]::new()
foreach ($item in ($items | Sort-Object -Property RelPath)) {
    $payload = if (-not [string]::IsNullOrEmpty($item.SourcePath)) { [System.IO.File]::ReadAllBytes($item.SourcePath) } elseif ($null -ne $item.Bytes) { [byte[]]$item.Bytes } else { throw "No source for $($item.RelPath)" }
    if ($item.IsPeX64) { Assert-PeX64Bytes $payload "Source binary '$($item.RelPath)'" }
    $prepared.Add([PSCustomObject]@{ RelPath = $item.RelPath; Bytes = $payload; Sha256 = (Get-BytesSha256Hex $payload); IsPeX64 = $item.IsPeX64 })
}
$checksumText = (($prepared | ForEach-Object { "$($_.Sha256)  $($_.RelPath)" }) -join "`n") + "`n"
$checksumBytes = $Utf8NoBom.GetBytes($checksumText)
$prepared.Add([PSCustomObject]@{ RelPath = 'SHA256SUMS.txt'; Bytes = $checksumBytes; Sha256 = (Get-BytesSha256Hex $checksumBytes); IsPeX64 = $false })

if (-not (Test-Path -LiteralPath $OutRoot -PathType Container)) { New-Item -ItemType Directory -Path $OutRoot -Force | Out-Null }
$ZipPath = Join-Path $OutRoot ($BundleName + '.zip')
if (Test-Path -LiteralPath $ZipPath -PathType Leaf) { Remove-Item -LiteralPath $ZipPath -Force }
$zip = [System.IO.Compression.ZipFile]::Open($ZipPath, [System.IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($entry in $prepared) {
        $zipEntry = $zip.CreateEntry($BundlePrefix + $entry.RelPath, [System.IO.Compression.CompressionLevel]::Optimal)
        $stream = $zipEntry.Open()
        try { $stream.Write($entry.Bytes, 0, $entry.Bytes.Length) } finally { $stream.Dispose() }
    }
} finally { $zip.Dispose() }

$verify = [System.IO.Compression.ZipFile]::OpenRead($ZipPath)
try {
    foreach ($expected in $prepared) {
        $zipEntry = $verify.GetEntry($BundlePrefix + $expected.RelPath)
        if ($null -eq $zipEntry) { throw "Missing expected ZIP entry '$($expected.RelPath)'." }
        $ms = [System.IO.MemoryStream]::new()
        try { $s = $zipEntry.Open(); try { $s.CopyTo($ms) } finally { $s.Dispose() }; $bytes = $ms.ToArray() } finally { $ms.Dispose() }
        if ((Get-BytesSha256Hex $bytes) -cne $expected.Sha256) { throw "Packaged entry '$($expected.RelPath)' SHA-256 mismatch." }
        if ($expected.IsPeX64) { Assert-PeX64Bytes $bytes "Packaged binary '$($expected.RelPath)'" }
    }
} finally { $verify.Dispose() }

$archiveSha256 = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Output "Packaged VISE Kelvaroq bundle ZIP:"
Write-Output "  Archive : $ZipPath"
Write-Output "  Config  : $Config"
Write-Output "  Files   : $($prepared.Count)"
Write-Output "  SHA256  : $archiveSha256"

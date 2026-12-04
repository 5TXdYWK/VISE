param(
    [Parameter(Mandatory = $true)][string]$Archive,
    [Parameter(Mandatory = $true)][string]$BuiltPlugin,
    [Parameter(Mandatory = $true)][string]$BuiltDemo
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Confirm-PackagedX64Binary {
    param(
        [System.IO.Compression.ZipArchiveEntry]$Entry,
        [string]$BuiltPath
    )

    $data = [System.IO.MemoryStream]::new()
    try {
        $stream = $Entry.Open()
        try {
            $stream.CopyTo($data)
        } finally {
            $stream.Dispose()
        }

        $bytes = $data.ToArray()
        if ($bytes.Length -lt 64 -or [BitConverter]::ToUInt16($bytes, 0) -ne 0x5a4d) {
            throw "Packaged $($Entry.Name) is missing a DOS header"
        }
        $pe = [BitConverter]::ToInt32($bytes, 60)
        if ($pe -lt 64 -or $pe -gt $bytes.Length - 6 -or
            [BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550 -or
            [BitConverter]::ToUInt16($bytes, $pe + 4) -ne 0x8664) {
            throw "Packaged $($Entry.Name) is not an x64 PE image"
        }

        $data.Position = 0
        $packagedHash = (Get-FileHash -InputStream $data -Algorithm SHA256).Hash
        $buildHash = (Get-FileHash -LiteralPath $BuiltPath -Algorithm SHA256).Hash
        if ($packagedHash -cne $buildHash) {
            throw "Packaged $($Entry.Name) differs from the built binary"
        }
    } finally {
        $data.Dispose()
    }
}

$archiveFile = Get-Item -LiteralPath $Archive
$prefix = $archiveFile.BaseName + '/'
$expected = @(
    'bin/vise-luau.asi'
    'bin/vise-offline-demo.exe'
    'include/vise.h'
    'include/vise.hpp'
    'include/vise_luau.h'
    'README.md'
    'licenses/VISE.txt'
    'licenses/Luau.txt'
    'examples/hello.luau'
    'examples/demo/original.luau'
    'examples/demo/edited.luau'
)
$zip = [System.IO.Compression.ZipFile]::OpenRead($archiveFile.FullName)
try {
    $entries = @($zip.Entries | Where-Object Name)
    $expectedPaths = @($expected | ForEach-Object { $prefix + $_ })
    if (Compare-Object ($entries.FullName | Sort-Object) ($expectedPaths | Sort-Object) -CaseSensitive) {
        throw 'Unexpected offline Luau package inventory'
    }

    Confirm-PackagedX64Binary -Entry ($zip.GetEntry($prefix + 'bin/vise-luau.asi')) -BuiltPath $BuiltPlugin
    Confirm-PackagedX64Binary -Entry ($zip.GetEntry($prefix + 'bin/vise-offline-demo.exe')) -BuiltPath $BuiltDemo
} finally {
    $zip.Dispose()
}

Write-Output "Verified x64 offline Luau ZIP with $($expected.Count) files."
Get-FileHash -LiteralPath $archiveFile.FullName -Algorithm SHA256

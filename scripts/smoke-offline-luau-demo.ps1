param(
    [Parameter(Mandatory = $true)][string]$Archive,
    [Parameter(Mandatory = $true)][string]$ExtractionParent
)

$ErrorActionPreference = 'Stop'
$archiveFile = Get-Item -LiteralPath $Archive
$parent = Get-Item -LiteralPath $ExtractionParent
$nonce = [Guid]::NewGuid().ToString('N').Substring(0, 8)
$extraction = Join-Path $parent.FullName "Extracted VISE demo $nonce"
if (Test-Path -LiteralPath $extraction) {
    throw 'Expected a fresh extraction directory'
}
Expand-Archive -LiteralPath $archiveFile.FullName -DestinationPath $extraction
$package = Join-Path $extraction $archiveFile.BaseName
$demo = Join-Path $package 'bin/vise-offline-demo.exe'

Push-Location -LiteralPath $parent.FullName
try {
    $output = @('edit', 'break', 'reset', 'quit') | & $demo
    $demoExit = $LASTEXITCODE
} finally {
    Pop-Location
}
$output
if ($demoExit -ne 0) {
    throw "Extracted demo exited with $demoExit"
}

$sequence = @(
    'Original script loaded'
    'Original script tick 1'
    'Edited script loaded'
    'Edited script tick 1'
    'Luau reload rejected'
    'Edited script tick 3'
    'Original script loaded'
    'Original script tick 1'
    'Demo stopped.'
)
$pattern = '(?s)' + (($sequence | ForEach-Object { [regex]::Escape($_) }) -join '.*?')
if (($output -join "`n") -cnotmatch $pattern) {
    throw 'Extracted demo did not show the expected last-good reload sequence'
}
Write-Output "Fresh extraction and demo verified: $extraction"

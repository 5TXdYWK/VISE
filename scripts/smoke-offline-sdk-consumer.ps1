param(
    [Parameter(Mandatory = $true)][string]$Archive,
    [Parameter(Mandatory = $true)][string]$ExtractionParent
)

$ErrorActionPreference = 'Stop'
$archiveFile = Get-Item -LiteralPath $Archive
$parent = Get-Item -LiteralPath $ExtractionParent
$nonce = [Guid]::NewGuid().ToString('N').Substring(0, 8)
$workspace = Join-Path $parent.FullName "VISE external SDK $nonce"
if (Test-Path -LiteralPath $workspace) {
    throw 'Expected a fresh external SDK workspace'
}

$extraction = Join-Path $workspace 'Extracted SDK package'
Expand-Archive -LiteralPath $archiveFile.FullName -DestinationPath $extraction
$kit = Join-Path $extraction $archiveFile.BaseName
$source = Join-Path $workspace 'Independent consumer source'
$build = Join-Path $workspace 'Independent consumer build'
$sample = Join-Path $kit 'examples/sdk-consumer'
Copy-Item -LiteralPath $sample -Destination $source -Recurse

cmake -S $source -B $build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$kit" -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
if ($LASTEXITCODE -ne 0) { throw 'External SDK configure failed' }
$cache = Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt')
$found = @($cache | Where-Object { $_.StartsWith('VISE_DIR:PATH=') })
$expected = (Join-Path $kit 'lib/cmake/VISE').Replace('\', '/')
if ($found.Count -ne 1 -or $found[0] -ne "VISE_DIR:PATH=$expected") {
    throw 'The consumer did not resolve the SDK config from the extracted package'
}
cmake --build $build --config Release --parallel 4
if ($LASTEXITCODE -ne 0) { throw 'External SDK build failed' }

$hostExe = Join-Path $kit 'bin/vise-sdk-host.exe'
foreach ($language in @(@{ File = 'sdk_c.asi'; Label = 'C' }, @{ File = 'sdk_cpp.asi'; Label = 'C++' })) {
    $plugin = Join-Path $build ("modules/Release/" + $language.File)
    $lines = @(& $hostExe $plugin)
    if ($LASTEXITCODE -ne 0) { throw "Offline host could not load $($language.File)" }
    $lines
    $label = $language.Label
    $sequence = @("SDK $label init", "SDK $label tick", "SDK $label tick", "SDK $label shutdown", 'VISE SDK host finished.')
    if (($lines -join "`n") -cne ($sequence -join "`n")) {
        throw "Unexpected init, tick, or shutdown sequence for $($language.File)"
    }
}
Write-Output "Verified relocated SDK and separate C and C++ consumers: $workspace"

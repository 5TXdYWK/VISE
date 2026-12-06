@echo off
setlocal DisableDelayedExpansion
title VISE - VI Script Extender 1-Click Installer
set "VISE_SCRIPT_PATH=%~f0"
set "VISE_BUNDLE_DIR=%~dp0"
set "PS_EXE=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if not exist "%PS_EXE%" set "PS_EXE=powershell.exe"
"%PS_EXE%" -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $p=$env:VISE_SCRIPT_PATH; $src=[System.IO.File]::ReadAllText($p); $m='#__VISE_'+'PS_START__'; $i=$src.IndexOf($m); if($i -lt 0){throw 'Installer payload marker not found.'}; $code=$src.Substring($i+$m.Length); & ([scriptblock]::Create($code))"
set "VISE_EXIT=%ERRORLEVEL%"
if not "%VISE_EXIT%"=="0" (
    echo.
    echo [ERROR] VISE Installer exited with code %VISE_EXIT%.
    pause
)
exit /b %VISE_EXIT%
#__VISE_PS_START__

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# ---------------------------------------------------------------------------
# Constants & Configuration
# ---------------------------------------------------------------------------
$FLUXER_URL    = 'https://fluxer.gg/qVj9nZUv'
$NATIVE_DB_URL = 'https://letilav0.github.io/VISE/'
$RUNNER_EXES   = @('larp.exe', 'vesper.exe', 'victory.exe', 'darner.exe')
$RUNNER_PROCS  = @('larp', 'vesper', 'victory', 'darner')
$MANIFEST_NAME = '.vise-install-manifest.json'
$UTF8_NO_BOM   = [System.Text.UTF8Encoding]::new($false)

$DEFAULT_VISE_INI = @(
    '[vise]'
    'tick_hz = 60'
    'log_level = info'
    'enable_luau_watch = true'
) -join "`n"
$DEFAULT_VISE_INI += "`n"

$DEFAULT_MODS_README = "Drop loose override files into subfolders matching RAGE mounts:`r`n" +
    "  mods/common/data/handling.meta  ->  common:/data/handling.meta`r`n" +
    "  mods/platform/data/...          ->  platform:/data/...`r`n" +
    "  mods/g/common.rpf               ->  g:/common.rpf`r`n`r`n" +
    "For single-file streaming overrides and brand-new add-on assets (zero .rpf copying), drop files into mods/stream/ (see mods/stream/README.txt).`r`n"

$DEFAULT_STREAM_README = "VISE Layer 2 Streaming Overrides & Add-Ons (mods/stream/)`r`n" +
    "=========================================================`r`n" +
    "Drop individual RAGE9 streaming files (.zft, .zdr, .ztd, .zcd, .zdd, .zbn, .zmap, .ztyp, .zmt, etc.) directly into this folder (or any subfolder) to override stock streaming assets or register brand-new add-on assets without copying .rpf archives.`r`n`r`n" +
    "Examples:`r`n" +
    "  mods/stream/adder.zdr              -> overrides existing streaming drawable`r`n" +
    "  mods/stream/my_pack/custom.ztd     -> registers brand-new add-on texture dictionary`r`n`r`n" +
    "Notes:`r`n" +
    "- Subfolders are scanned recursively.`r`n" +
    "- README.txt, .txt, .md, and .ini files are ignored.`r`n" +
    "- Symlinks, '..' traversal, and paths longer than 250 bytes are rejected.`r`n"

# Resolve bundle directory from %~dp0 so CWD never matters.
$BundleDir = [System.IO.Path]::GetFullPath($env:VISE_BUNDLE_DIR).TrimEnd('\')
if ($BundleDir -match '^[A-Za-z]:$') {
    $BundleDir += '\'
}
$BundleFolderName = Split-Path -Leaf $BundleDir

# ---------------------------------------------------------------------------
# Console & UI Helpers
# ---------------------------------------------------------------------------
function Test-IsInteractiveConsole {
    try {
        return (-not [Console]::IsInputRedirected) -and (-not [Console]::IsOutputRedirected)
    } catch {
        return $false
    }
}

function Clear-ScreenSafe {
    if (Test-IsInteractiveConsole) {
        try { Clear-Host } catch {}
    }
}

function Read-PromptLine {
    param([string]$PromptText)
    Write-Host -NoNewline $PromptText -ForegroundColor White
    try {
        $line = [Console]::ReadLine()
        return $line
    } catch {
        return $null
    }
}

function Wait-ForEnter {
    param([string]$Message = 'Press Enter to return to the menu...')
    Write-Host ''
    $null = Read-PromptLine "  $Message"
}

function Show-Banner {
    Clear-ScreenSafe
    try { $Host.UI.RawUI.WindowTitle = 'VISE - VI Script Extender 1-Click Installer' } catch {}
    Write-Host ''
    Write-Host '  ======================================================================' -ForegroundColor Cyan
    Write-Host '   __      __  _____   _____   ______' -ForegroundColor Cyan
    Write-Host '   \ \    / / |_   _| / ____| |  ____|' -ForegroundColor Cyan
    Write-Host '    \ \  / /    | |  | (___   | |__' -ForegroundColor Cyan
    Write-Host '     \ \/ /     | |   \___ \  |  __|' -ForegroundColor Cyan
    Write-Host '      \  /     _| |_  ____) | | |____' -ForegroundColor Cyan
    Write-Host '       \/     |_____||_____/  |______|' -ForegroundColor Cyan
    Write-Host ''
    Write-Host '         VISE - VI Script Extender 1-Click Installer' -ForegroundColor White
    Write-Host '  ======================================================================' -ForegroundColor Cyan
    Write-Host "  Bundle : $BundleDir" -ForegroundColor DarkGray
    Write-Host '  Fluxer : https://fluxer.gg/qVj9nZUv   |   Docs: letilav0.github.io/VISE' -ForegroundColor DarkGray
    Write-Host ''
}

function Write-Info {
    param([string]$Text)
    Write-Host "  [*] $Text" -ForegroundColor Cyan
}

function Write-Ok {
    param([string]$Text)
    Write-Host "  [OK] $Text" -ForegroundColor Green
}

function Write-Warn {
    param([string]$Text)
    Write-Host "  [!] $Text" -ForegroundColor Yellow
}

function Write-Err {
    param([string]$Text)
    Write-Host "  [ERROR] $Text" -ForegroundColor Red
}

function Open-UrlSafe {
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$Label
    )
    Write-Info "Opening $Label ($Url)..."
    try {
        Start-Process $Url | Out-Null
        Write-Ok "Opened in your default browser."
    } catch {
        Write-Warn "Could not launch browser automatically. Open this link manually:"
        Write-Host "      $Url" -ForegroundColor White
    }
}

# ---------------------------------------------------------------------------
# Path & Inspection Helpers
# ---------------------------------------------------------------------------
function Normalize-DirPath {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return '' }
    try {
        $full = [System.IO.Path]::GetFullPath($Path)
        $trimmed = $full.TrimEnd('\')
        if ($trimmed -match '^[A-Za-z]:$') {
            return ($trimmed + '\')
        }
        return $trimmed
    } catch {
        return ''
    }
}

function Sanitize-UserPath {
    param([string]$Raw)
    if ([string]::IsNullOrWhiteSpace($Raw)) { return '' }
    $p = $Raw.Trim()
    # Handle terminals that paste "& 'C:\path'" on drag-and-drop.
    if ($p.StartsWith('& ')) {
        $p = $p.Substring(2).Trim()
    }
    while ($p.Length -ge 2 -and (
        ($p.StartsWith('"') -and $p.EndsWith('"')) -or
        ($p.StartsWith("'") -and $p.EndsWith("'"))
    )) {
        $p = $p.Substring(1, $p.Length - 2).Trim()
    }
    $p = $p.Trim('"', "'").Trim()
    return $p
}

function Test-BundleReady {
    $xinputPath = Join-Path $BundleDir 'xinput1_4.dll'
    $corePath   = Join-Path $BundleDir 'vise_core.dll'
    return (Test-Path -LiteralPath $xinputPath -PathType Leaf) -and (Test-Path -LiteralPath $corePath -PathType Leaf)
}

function Get-RunnerExesInDir {
    param([Parameter(Mandatory = $true)][string]$Dir)
    $found = [System.Collections.Generic.List[string]]::new()
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) {
        return @()
    }
    foreach ($exe in $RUNNER_EXES) {
        $candidate = Join-Path $Dir $exe
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            $found.Add($exe)
        }
    }
    return @($found)
}

function Test-IsGameDataFolder {
    param([Parameter(Mandatory = $true)][string]$Dir)
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) {
        return $false
    }
    $gameExe = Join-Path $Dir 'game_scarlett_master.exe'
    if (Test-Path -LiteralPath $gameExe -PathType Leaf) {
        return $true
    }
    try {
        $rpfFiles = @(Get-ChildItem -LiteralPath $Dir -Filter '*.rpf' -File -ErrorAction SilentlyContinue | Select-Object -First 1)
        if ($rpfFiles.Count -gt 0) {
            return $true
        }
    } catch {}
    return $false
}

function Test-HasViseInstalled {
    param([Parameter(Mandatory = $true)][string]$Dir)
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) {
        return $false
    }
    return (
        (Test-Path -LiteralPath (Join-Path $Dir 'vise_core.dll') -PathType Leaf) -or
        (Test-Path -LiteralPath (Join-Path $Dir $MANIFEST_NAME) -PathType Leaf)
    )
}

function Get-RunningRunners {
    $results = [System.Collections.Generic.List[object]]::new()
    foreach ($procName in $RUNNER_PROCS) {
        $procs = @()
        try {
            $procs = @(Get-Process -Name $procName -ErrorAction SilentlyContinue)
        } catch {}
        foreach ($proc in $procs) {
            $exePath = $null
            try { $exePath = $proc.Path } catch {}
            if ([string]::IsNullOrWhiteSpace($exePath)) {
                try {
                    $cim = Get-CimInstance -ClassName Win32_Process -Filter "ProcessId=$($proc.Id)" -ErrorAction SilentlyContinue
                    if ($null -ne $cim -and -not [string]::IsNullOrWhiteSpace($cim.ExecutablePath)) {
                        $exePath = $cim.ExecutablePath
                    }
                } catch {}
            }
            $dirPath = if (-not [string]::IsNullOrWhiteSpace($exePath)) {
                Normalize-DirPath (Split-Path -Parent $exePath)
            } else {
                ''
            }
            $results.Add([PSCustomObject]@{
                Name      = $procName + '.exe'
                Pid       = $proc.Id
                ExePath   = $exePath
                DirPath   = $dirPath
            })
        }
    }
    return @($results)
}

function Find-CandidateRunnerFolders {
    $seen = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $candidates = [System.Collections.Generic.List[object]]::new()
    $sw = [System.Diagnostics.Stopwatch]::StartNew()

    $addCandidate = {
        param([string]$Dir, [string]$ExeName, [bool]$IsRunning, [string]$Source)
        $norm = Normalize-DirPath $Dir
        if ([string]::IsNullOrWhiteSpace($norm)) { return }
        if (-not (Test-Path -LiteralPath $norm -PathType Container)) { return }
        if ($seen.Add($norm)) {
            $candidates.Add([PSCustomObject]@{
                DirPath       = $norm
                ExeName       = $ExeName
                IsRunning     = $IsRunning
                ViseInstalled = (Test-HasViseInstalled -Dir $norm)
                Source        = $Source
            })
        }
    }

    $inspectDir = {
        param([string]$Dir, [string]$Source)
        if ([string]::IsNullOrWhiteSpace($Dir)) { return }
        if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return }
        $exes = @(Get-RunnerExesInDir -Dir $Dir)
        if ($exes.Count -gt 0) {
            & $addCandidate $Dir $exes[0] $false $Source
        }
        # Also check Cargo target/release and target/diag for Rust runners (e.g. victory.exe).
        foreach ($sub in @('target\release', 'target\diag')) {
            $subDir = Join-Path $Dir $sub
            if (Test-Path -LiteralPath $subDir -PathType Container) {
                $subExes = @(Get-RunnerExesInDir -Dir $subDir)
                if ($subExes.Count -gt 0) {
                    & $addCandidate $subDir $subExes[0] $false $Source
                }
            }
        }
    }

    # 1. Running runner processes first (highest priority).
    foreach ($rr in @(Get-RunningRunners)) {
        if (-not [string]::IsNullOrWhiteSpace($rr.DirPath)) {
            & $addCandidate $rr.DirPath $rr.Name $true 'running process'
        }
    }

    # 2. Bundle directory, its parent, and sibling directories.
    & $inspectDir $BundleDir 'bundle folder'
    $bundleParent = Split-Path -Parent $BundleDir
    if (-not [string]::IsNullOrWhiteSpace($bundleParent) -and (Test-Path -LiteralPath $bundleParent -PathType Container)) {
        & $inspectDir $bundleParent 'parent folder'
        try {
            $siblings = @(Get-ChildItem -LiteralPath $bundleParent -Directory -ErrorAction SilentlyContinue | Select-Object -First 40)
            foreach ($sib in $siblings) {
                if ($sw.ElapsedMilliseconds -gt 1800) { break }
                & $inspectDir $sib.FullName 'nearby folder'
            }
        } catch {}
    }

    # 3. Common user folders (Desktop, Downloads, Documents, LocalAppData).
    $userRoots = @(
        [Environment]::GetFolderPath('Desktop'),
        (Join-Path $env:USERPROFILE 'Downloads'),
        [Environment]::GetFolderPath('MyDocuments')
    )
    foreach ($root in $userRoots) {
        if ($sw.ElapsedMilliseconds -gt 1800) { break }
        if ([string]::IsNullOrWhiteSpace($root) -or -not (Test-Path -LiteralPath $root -PathType Container)) { continue }
        & $inspectDir $root 'user folder'
        try {
            $subDirs = @(Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue | Select-Object -First 60)
            foreach ($sd in $subDirs) {
                if ($sw.ElapsedMilliseconds -gt 1800) { break }
                & $inspectDir $sd.FullName 'user folder'
            }
        } catch {}
    }

    # 4. Fixed drives: targeted scan of common runner / Games folders.
    $namePatterns = @('*larp*', '*vesper*', '*victory*', '*darner*', '*runner*', '*gta*', '*vise*')
    try {
        $drives = @([System.IO.DriveInfo]::GetDrives() | Where-Object { $_.DriveType -eq [System.IO.DriveType]::Fixed -and $_.IsReady })
        foreach ($drv in $drives) {
            if ($sw.ElapsedMilliseconds -gt 2000) { break }
            $driveRoot = $drv.RootDirectory.FullName
            $topDirs = @()
            try {
                $topDirs = @(Get-ChildItem -LiteralPath $driveRoot -Directory -ErrorAction SilentlyContinue)
            } catch {}
            foreach ($td in $topDirs) {
                if ($sw.ElapsedMilliseconds -gt 2000) { break }
                $matchTop = $false
                foreach ($pat in $namePatterns) {
                    if ($td.Name -like $pat) { $matchTop = $true; break }
                }
                if ($matchTop) {
                    & $inspectDir $td.FullName 'drive scan'
                    try {
                        $nested = @(Get-ChildItem -LiteralPath $td.FullName -Directory -ErrorAction SilentlyContinue | Select-Object -First 25)
                        foreach ($nd in $nested) {
                            if ($sw.ElapsedMilliseconds -gt 2000) { break }
                            & $inspectDir $nd.FullName 'drive scan'
                        }
                    } catch {}
                } elseif ($td.Name -ieq 'Games' -or $td.Name -ieq 'Modding' -or $td.Name -ieq 'Emulators') {
                    try {
                        $gameDirs = @(Get-ChildItem -LiteralPath $td.FullName -Directory -ErrorAction SilentlyContinue | Select-Object -First 35)
                        foreach ($gd in $gameDirs) {
                            if ($sw.ElapsedMilliseconds -gt 2000) { break }
                            & $inspectDir $gd.FullName 'Games folder'
                        }
                    } catch {}
                }
            }
        }
    } catch {}

    return @($candidates)
}

function Show-FolderBrowserDialog {
    param([string]$Description = 'Select your runner folder (containing larp.exe, vesper.exe, victory.exe, or darner.exe)')
    try {
        Add-Type -AssemblyName System.Windows.Forms -ErrorAction Stop
        $owner = New-Object System.Windows.Forms.Form
        $owner.TopMost = $true
        $owner.StartPosition = [System.Windows.Forms.FormStartPosition]::CenterScreen
        $owner.Opacity = 0
        $owner.ShowInTaskbar = $false

        $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
        $dlg.Description = $Description
        $dlg.ShowNewFolderButton = $false
        try {
            $res = $dlg.ShowDialog($owner)
            if ($res -eq [System.Windows.Forms.DialogResult]::OK -and -not [string]::IsNullOrWhiteSpace($dlg.SelectedPath)) {
                return $dlg.SelectedPath
            }
        } finally {
            $dlg.Dispose()
            $owner.Dispose()
        }
    } catch {
        Write-Warn "Folder picker dialog is unavailable in this session. Paste or drag-and-drop the folder path instead."
    }
    return ''
}

function Resolve-TargetRunnerFolder {
    param(
        [Parameter(Mandatory = $true)][string]$Mode # 'install' or 'uninstall'
    )

    Write-Info 'Scanning for runner folders (larp.exe, vesper.exe, victory.exe, darner.exe)...'
    $detected = @(Find-CandidateRunnerFolders)

    while ($true) {
        Write-Host ''
        if ($detected.Count -gt 0) {
            Write-Host '  Detected runner folder(s):' -ForegroundColor White
            for ($i = 0; $i -lt $detected.Count; $i++) {
                $item = $detected[$i]
                $tags = [System.Collections.Generic.List[string]]::new()
                $tags.Add($item.ExeName)
                if ($item.IsRunning) { $tags.Add('RUNNING') }
                if ($item.ViseInstalled) { $tags.Add('VISE installed') }
                $tagText = "[$($tags -join ' | ')]"
                $color = if ($item.IsRunning) { 'Yellow' } elseif ($item.ViseInstalled) { 'Green' } else { 'Cyan' }
                Write-Host ("    [{0}] {1}  " -f ($i + 1), $item.DirPath) -NoNewline -ForegroundColor White
                Write-Host $tagText -ForegroundColor $color
            }
            Write-Host ''
            Write-Host '  Enter a number above, paste/drag-and-drop a folder (or runner .exe),' -ForegroundColor Gray
            Write-Host '  type B to open Folder Browser, or press Enter / 0 to cancel.' -ForegroundColor Gray
        } else {
            Write-Warn 'No runner folders were auto-detected.'
            Write-Host ''
            Write-Host '  Paste or drag-and-drop your runner folder (or runner .exe) below,' -ForegroundColor Gray
            Write-Host '  type B to open Folder Browser, or press Enter / 0 to cancel.' -ForegroundColor Gray
        }
        Write-Host ''

        $rawInput = Read-PromptLine '  Target folder > '
        if ($null -eq $rawInput) { return $null }
        $trimmed = $rawInput.Trim()
        if ([string]::IsNullOrWhiteSpace($trimmed) -or $trimmed -eq '0' -or $trimmed -ieq 'q' -or $trimmed -ieq 'cancel') {
            return $null
        }

        $chosenPath = ''
        if ($trimmed -ieq 'b' -or $trimmed -ieq 'browse') {
            $chosenPath = Show-FolderBrowserDialog
            if ([string]::IsNullOrWhiteSpace($chosenPath)) {
                continue
            }
        } elseif ($trimmed -match '^\d+$') {
            $idx = [int]$trimmed - 1
            if ($idx -ge 0 -and $idx -lt $detected.Count) {
                $chosenPath = $detected[$idx].DirPath
            } else {
                Write-Warn "Invalid selection '$trimmed'. Pick 1..$($detected.Count) or paste a folder path."
                continue
            }
        } else {
            $chosenPath = Sanitize-UserPath $trimmed
        }

        if ([string]::IsNullOrWhiteSpace($chosenPath)) {
            Write-Warn 'Empty path. Please try again.'
            continue
        }

        # If the user dragged or pasted the runner .exe itself, use its parent folder cleanly.
        if (Test-Path -LiteralPath $chosenPath -PathType Leaf) {
            $leafName = Split-Path -Leaf $chosenPath
            $parentDir = Split-Path -Parent $chosenPath
            Write-Info "File '$leafName' detected -> using its folder: $parentDir"
            $chosenPath = $parentDir
        }

        $targetDir = Normalize-DirPath $chosenPath
        if ([string]::IsNullOrWhiteSpace($targetDir) -or -not (Test-Path -LiteralPath $targetDir -PathType Container)) {
            Write-Err "Folder does not exist: $chosenPath"
            continue
        }

        # Validate folder contents.
        $runnerExes = @(Get-RunnerExesInDir -Dir $targetDir)

        # Check if user picked a runner repo root containing target\release or target\diag.
        if ($runnerExes.Count -eq 0) {
            foreach ($sub in @('target\release', 'target\diag')) {
                $subDir = Join-Path $targetDir $sub
                $subExes = @(Get-RunnerExesInDir -Dir $subDir)
                if ($subExes.Count -gt 0) {
                    Write-Host ''
                    Write-Info "Found $($subExes[0]) inside subfolder: $subDir"
                    $useSub = Read-PromptLine '  Use that subfolder instead? [Y/n]: '
                    if ($null -eq $useSub -or [string]::IsNullOrWhiteSpace($useSub) -or $useSub.Trim() -match '^[Yy]') {
                        $targetDir = Normalize-DirPath $subDir
                        $runnerExes = $subExes
                    }
                    break
                }
            }
        }

        # CRITICAL SAFETY CHECK: warn & block GTA VI game data folder (.rpf / game_scarlett_master.exe).
        if ($runnerExes.Count -eq 0 -and (Test-IsGameDataFolder -Dir $targetDir)) {
            Write-Host ''
            Write-Host '  ====================================================================' -ForegroundColor Red
            Write-Err  'WRONG FOLDER DETECTED!'
            Write-Host '      This looks like your GTA VI game files folder' -ForegroundColor Red
            Write-Host '      (found game_scarlett_master.exe and/or .rpf archives).' -ForegroundColor Red
            Write-Host ''
            Write-Host '      Do NOT install VISE into the GTA VI game folder!' -ForegroundColor Yellow
            Write-Host '      Select your RUNNER folder instead (where larp.exe, vesper.exe,' -ForegroundColor Yellow
            Write-Host '      victory.exe, or darner.exe is located).' -ForegroundColor Yellow
            Write-Host '  ====================================================================' -ForegroundColor Red
            continue
        }

        if ($runnerExes.Count -gt 0) {
            Write-Ok "Runner verified: $($runnerExes -join ', ') in $targetDir"
            return [PSCustomObject]@{
                DirPath    = $targetDir
                RunnerExes = $runnerExes
            }
        }

        # For uninstall, allow proceeding if VISE files are already present even without a known exe.
        if ($Mode -eq 'uninstall' -and (Test-HasViseInstalled -Dir $targetDir)) {
            Write-Ok "Existing VISE installation detected in $targetDir"
            return [PSCustomObject]@{
                DirPath    = $targetDir
                RunnerExes = @()
            }
        }

        # Neither a known runner nor game folder -> warn clearly and require explicit confirmation.
        Write-Host ''
        Write-Warn "No supported runner executable ($($RUNNER_EXES -join ', ')) was found in:"
        Write-Host "      $targetDir" -ForegroundColor White
        $otherExes = @()
        try {
            $otherExes = @(Get-ChildItem -LiteralPath $targetDir -Filter '*.exe' -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name -First 8)
        } catch {}
        if ($otherExes.Count -gt 0) {
            Write-Host "      Other .exe files here: $($otherExes -join ', ')" -ForegroundColor DarkGray
        } else {
            Write-Host '      No .exe files were found in this folder at all.' -ForegroundColor DarkGray
        }
        $confirm = Read-PromptLine '  Continue with this folder anyway (custom/renamed runner)? [y/N]: '
        if ($null -ne $confirm -and $confirm.Trim() -match '^[Yy]') {
            return [PSCustomObject]@{
                DirPath    = $targetDir
                RunnerExes = $otherExes
            }
        }
    }
}

function Wait-ForRunnerClosed {
    param([Parameter(Mandatory = $true)][string]$TargetDir)
    while ($true) {
        $runningHere = @(Get-RunningRunners | Where-Object {
            -not [string]::IsNullOrWhiteSpace($_.DirPath) -and ($_.DirPath -ieq $TargetDir)
        })
        if ($runningHere.Count -eq 0) {
            return $true
        }
        $names = ($runningHere | ForEach-Object { "$($_.Name) (PID $($_.Pid))" }) -join ', '
        Write-Host ''
        Write-Warn "Runner is currently running from this folder: $names"
        Write-Host '      Please close the runner before installing/uninstalling so DLLs are not locked.' -ForegroundColor Yellow
        $ans = Read-PromptLine '  Press Enter to re-check after closing, or type C to cancel: '
        if ($null -eq $ans -or $ans.Trim() -ieq 'c' -or $ans.Trim() -ieq 'cancel') {
            return $false
        }
    }
}

function Get-FileSha256Lower {
    param([Parameter(Mandatory = $true)][string]$LiteralPath)
    return (Get-FileHash -LiteralPath $LiteralPath -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-TextNormalized {
    param([string]$Text)
    if ($null -eq $Text) { return '' }
    return ($Text -replace "`r`n", "`n").Trim()
}

function Copy-DirectoryRecursiveTracked {
    param(
        [Parameter(Mandatory = $true)][string]$SourceDir,
        [Parameter(Mandatory = $true)][string]$DestRoot,
        [Parameter(Mandatory = $true)][string]$RelRoot,
        [Parameter(Mandatory = $true)][System.Collections.Generic.List[string]]$TrackedFiles,
        [Parameter(Mandatory = $true)][bool]$SameFolder
    )
    if (-not (Test-Path -LiteralPath $SourceDir -PathType Container)) {
        return 0
    }
    $destBase = Join-Path $DestRoot $RelRoot
    if (-not (Test-Path -LiteralPath $destBase -PathType Container)) {
        New-Item -ItemType Directory -Path $destBase -Force | Out-Null
    }
    $count = 0
    $files = @(Get-ChildItem -LiteralPath $SourceDir -File -Recurse -ErrorAction Stop)
    foreach ($f in $files) {
        $relInside = $f.FullName.Substring($SourceDir.Length).TrimStart('\', '/')
        $relTarget = ($RelRoot + '/' + ($relInside -replace '\\', '/'))
        $destFile  = Join-Path $DestRoot ($relTarget -replace '/', '\')
        $destDir   = Split-Path -Parent $destFile
        if (-not (Test-Path -LiteralPath $destDir -PathType Container)) {
            New-Item -ItemType Directory -Path $destDir -Force | Out-Null
        }
        if (-not $SameFolder) {
            Copy-Item -LiteralPath $f.FullName -Destination $destFile -Force
        }
        $TrackedFiles.Add($relTarget)
        $count++
    }
    return $count
}

# ---------------------------------------------------------------------------
# Action 1: Install / Update VISE
# ---------------------------------------------------------------------------
function Invoke-InstallVise {
    Show-Banner
    Write-Host '  --- Install / Update VISE ---' -ForegroundColor White
    Write-Host ''

    if (-not (Test-BundleReady)) {
        Write-Err 'Required VISE files (xinput1_4.dll / vise_core.dll) were not found next to Install-VISE.cmd!'
        Write-Host ''
        Write-Host '  Did you double-click Install-VISE.cmd directly inside the ZIP archive?' -ForegroundColor Yellow
        Write-Host '  Please right-click the ZIP file -> "Extract All...", open the extracted' -ForegroundColor Yellow
        Write-Host '  folder, and double-click Install-VISE.cmd from there.' -ForegroundColor Yellow
        Wait-ForEnter
        return
    }

    $selection = Resolve-TargetRunnerFolder -Mode 'install'
    if ($null -eq $selection) {
        Write-Info 'Install cancelled.'
        Wait-ForEnter
        return
    }

    $targetDir = $selection.DirPath
    $sameFolder = ($targetDir -ieq $BundleDir)

    if (-not (Wait-ForRunnerClosed -TargetDir $targetDir)) {
        Write-Info 'Install cancelled.'
        Wait-ForEnter
        return
    }

    Write-Host ''
    Write-Info "Installing VISE into: $targetDir"
    if ($sameFolder) {
        Write-Info 'Bundle is already extracted directly inside the runner folder; verifying layout in place.'
    }

    $trackedFiles = [System.Collections.Generic.List[string]]::new()
    $backedUpExistingXinput = $false
    $iniStatus = 'created'

    try {
        # 1. Backup a non-VISE xinput1_4.dll if one already exists and VISE wasn't installed yet.
        $targetXinput = Join-Path $targetDir 'xinput1_4.dll'
        $xinputBak    = Join-Path $targetDir 'xinput1_4.dll.pre-vise.bak'
        if (-not $sameFolder -and (Test-Path -LiteralPath $targetXinput -PathType Leaf) -and -not (Test-HasViseInstalled -Dir $targetDir)) {
            if (-not (Test-Path -LiteralPath $xinputBak -PathType Leaf)) {
                Copy-Item -LiteralPath $targetXinput -Destination $xinputBak -Force
                $backedUpExistingXinput = $true
                Write-Info 'Backed up pre-existing xinput1_4.dll to xinput1_4.dll.pre-vise.bak'
            }
        }

        # 2. Core runtime DLLs.
        foreach ($dll in @('xinput1_4.dll', 'vise_core.dll')) {
            $src = Join-Path $BundleDir $dll
            $dst = Join-Path $targetDir $dll
            if (-not $sameFolder) {
                Copy-Item -LiteralPath $src -Destination $dst -Force
            }
            $trackedFiles.Add($dll)
            Write-Ok "Installed $dll"
        }

        # 3. vise.ini (preserve customized config or ask).
        $bundleIni = Join-Path $BundleDir 'vise.ini'
        $targetIni = Join-Path $targetDir 'vise.ini'
        $bundleIniText = if (Test-Path -LiteralPath $bundleIni -PathType Leaf) {
            [System.IO.File]::ReadAllText($bundleIni)
        } else {
            $DEFAULT_VISE_INI
        }

        if (Test-Path -LiteralPath $targetIni -PathType Leaf) {
            $existingIniText = [System.IO.File]::ReadAllText($targetIni)
            if ((Get-TextNormalized $existingIniText) -ceq (Get-TextNormalized $bundleIniText)) {
                $iniStatus = 'unchanged'
                Write-Ok 'vise.ini is already up to date'
            } else {
                Write-Host ''
                Write-Warn 'Existing customized vise.ini found in target folder.'
                Write-Host '      [K] Keep your existing vise.ini (Recommended)' -ForegroundColor Green
                Write-Host '      [O] Overwrite with default vise.ini (backs up old file to vise.ini.bak)' -ForegroundColor Yellow
                $iniChoice = Read-PromptLine '  Choose [K/o]: '
                if ($null -ne $iniChoice -and $iniChoice.Trim() -match '^[Oo]') {
                    Copy-Item -LiteralPath $targetIni -Destination (Join-Path $targetDir 'vise.ini.bak') -Force
                    [System.IO.File]::WriteAllText($targetIni, $bundleIniText, $UTF8_NO_BOM)
                    $iniStatus = 'overwritten (old saved to vise.ini.bak)'
                    Write-Ok 'Updated vise.ini (previous config backed up to vise.ini.bak)'
                } else {
                    $iniStatus = 'preserved (existing customized config kept)'
                    Write-Ok 'Preserved your existing vise.ini'
                }
            }
        } else {
            [System.IO.File]::WriteAllText($targetIni, $bundleIniText, $UTF8_NO_BOM)
            $iniStatus = 'created'
            Write-Ok 'Created default vise.ini'
        }
        $trackedFiles.Add('vise.ini')

        # 4. Copy profiles/, plugins/, scripts/.
        $profilesCount = Copy-DirectoryRecursiveTracked -SourceDir (Join-Path $BundleDir 'profiles') -DestRoot $targetDir -RelRoot 'profiles' -TrackedFiles $trackedFiles -SameFolder $sameFolder
        Write-Ok "Installed profiles/ ($profilesCount file(s))"

        $pluginsCount = Copy-DirectoryRecursiveTracked -SourceDir (Join-Path $BundleDir 'plugins') -DestRoot $targetDir -RelRoot 'plugins' -TrackedFiles $trackedFiles -SameFolder $sameFolder
        Write-Ok "Installed plugins/ ($pluginsCount file(s))"

        $scriptsCount = Copy-DirectoryRecursiveTracked -SourceDir (Join-Path $BundleDir 'scripts') -DestRoot $targetDir -RelRoot 'scripts' -TrackedFiles $trackedFiles -SameFolder $sameFolder
        Write-Ok "Installed scripts/ ($scriptsCount file(s))"

        # 5. Create mods/ and mods/stream/ with READMEs.
        $modsDir   = Join-Path $targetDir 'mods'
        $streamDir = Join-Path $modsDir 'stream'
        if (-not (Test-Path -LiteralPath $modsDir -PathType Container)) {
            New-Item -ItemType Directory -Path $modsDir -Force | Out-Null
        }
        if (-not (Test-Path -LiteralPath $streamDir -PathType Container)) {
            New-Item -ItemType Directory -Path $streamDir -Force | Out-Null
        }

        $srcModsReadme   = Join-Path $BundleDir 'mods\README.txt'
        $dstModsReadme   = Join-Path $modsDir 'README.txt'
        $srcStreamReadme = Join-Path $BundleDir 'mods\stream\README.txt'
        $dstStreamReadme = Join-Path $streamDir 'README.txt'

        if (Test-Path -LiteralPath $srcModsReadme -PathType Leaf) {
            if (-not $sameFolder) { Copy-Item -LiteralPath $srcModsReadme -Destination $dstModsReadme -Force }
        } else {
            [System.IO.File]::WriteAllText($dstModsReadme, $DEFAULT_MODS_README, $UTF8_NO_BOM)
        }
        $trackedFiles.Add('mods/README.txt')

        if (Test-Path -LiteralPath $srcStreamReadme -PathType Leaf) {
            if (-not $sameFolder) { Copy-Item -LiteralPath $srcStreamReadme -Destination $dstStreamReadme -Force }
        } else {
            [System.IO.File]::WriteAllText($dstStreamReadme, $DEFAULT_STREAM_README, $UTF8_NO_BOM)
        }
        $trackedFiles.Add('mods/stream/README.txt')
        Write-Ok 'Prepared mods/ and mods/stream/ (with READMEs)'

        # 6. Save clean install manifest for reliable future uninstall.
        $uniqueTracked = @($trackedFiles | Select-Object -Unique | Sort-Object)
        $manifestObj = [ordered]@{
            schema                    = 'vise.installer_manifest.v1'
            installed_at_utc          = [DateTime]::UtcNow.ToString('o')
            bundle_name               = $BundleFolderName
            runner_exes               = @($selection.RunnerExes)
            backed_up_existing_xinput = $backedUpExistingXinput
            installed_files           = $uniqueTracked
        }
        $manifestPath = Join-Path $targetDir $MANIFEST_NAME
        $manifestJson = ($manifestObj | ConvertTo-Json -Depth 4) + "`n"
        [System.IO.File]::WriteAllText($manifestPath, $manifestJson, $UTF8_NO_BOM)

        # 7. Summary banner.
        $installedPlugins = @()
        try {
            $installedPlugins = @(Get-ChildItem -LiteralPath (Join-Path $targetDir 'plugins') -Filter '*.asi' -File -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -ExpandProperty Name)
        } catch {}

        Write-Host ''
        Write-Host '  ====================================================================' -ForegroundColor Green
        Write-Host '   VISE INSTALLED SUCCESSFULLY!' -ForegroundColor Green
        Write-Host '  ====================================================================' -ForegroundColor Green
        Write-Host "  Target folder : $targetDir" -ForegroundColor White
        if ($selection.RunnerExes.Count -gt 0) {
            Write-Host "  Runner        : $($selection.RunnerExes -join ', ')" -ForegroundColor White
        }
        Write-Host "  Plugins       : $($installedPlugins -join ', ')" -ForegroundColor White
        Write-Host "  Config        : vise.ini ($iniStatus)" -ForegroundColor White
        Write-Host ''
        Write-Host '  Next steps:' -ForegroundColor Cyan
        Write-Host '    1. Launch your runner as usual -- VISE loads automatically.' -ForegroundColor Gray
        if ($installedPlugins -contains 'vise-menu.asi') {
            Write-Host '    2. Press F4 in-game to open the VISE Trainer Menu.' -ForegroundColor Gray
        }
        Write-Host '    3. Drop Luau scripts into scripts/ (auto hot-reload) and asset' -ForegroundColor Gray
        Write-Host '       overrides/add-ons into mods/ or mods/stream/.' -ForegroundColor Gray
        Write-Host '    4. Need help or want mods? Join Fluxer: https://fluxer.gg/qVj9nZUv' -ForegroundColor Gray
        Write-Host ''
    } catch [System.UnauthorizedAccessException] {
        Write-Host ''
        Write-Err "Permission denied while writing to '$targetDir'."
        Write-Host '      Try right-clicking Install-VISE.cmd -> "Run as administrator",' -ForegroundColor Yellow
        Write-Host '      or move your runner folder outside Program Files.' -ForegroundColor Yellow
    } catch [System.IO.IOException] {
        Write-Host ''
        Write-Err "File copy failed (file may be locked by a running runner): $($_.Exception.Message)"
        Write-Host '      Close your runner completely and run Install-VISE.cmd again.' -ForegroundColor Yellow
    } catch {
        Write-Host ''
        Write-Err "Install failed: $($_.Exception.Message)"
    }

    Wait-ForEnter
}

# ---------------------------------------------------------------------------
# Action 2: Uninstall VISE
# ---------------------------------------------------------------------------
function Invoke-UninstallVise {
    Show-Banner
    Write-Host '  --- Uninstall VISE ---' -ForegroundColor White
    Write-Host ''

    $selection = Resolve-TargetRunnerFolder -Mode 'uninstall'
    if ($null -eq $selection) {
        Write-Info 'Uninstall cancelled.'
        Wait-ForEnter
        return
    }

    $targetDir = $selection.DirPath

    if (-not (Wait-ForRunnerClosed -TargetDir $targetDir)) {
        Write-Info 'Uninstall cancelled.'
        Wait-ForEnter
        return
    }

    # Gather files to remove (manifest + fallback known VISE files).
    $manifestPath = Join-Path $targetDir $MANIFEST_NAME
    $filesToRemove = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $restoreXinputBackup = $false

    if (Test-Path -LiteralPath $manifestPath -PathType Leaf) {
        try {
            $mData = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
            if ($null -ne $mData.installed_files) {
                foreach ($rf in @($mData.installed_files)) {
                    if (-not [string]::IsNullOrWhiteSpace($rf)) {
                        [void]$filesToRemove.Add(($rf -replace '\\', '/'))
                    }
                }
            }
            if ($null -ne $mData.PSObject.Properties['backed_up_existing_xinput'] -and [bool]$mData.backed_up_existing_xinput) {
                $restoreXinputBackup = $true
            }
        } catch {
            Write-Warn "Could not parse $MANIFEST_NAME; falling back to standard VISE file list."
        }
    }

    # Standard VISE files (covers manual installs too; never includes runner exes or user saves/mods).
    $knownViseFiles = @(
        'xinput1_4.dll',
        'vise_core.dll',
        'vise.ini',
        'vise.ini.bak',
        'vise.log',
        'profiles/1.0.2.1.json',
        'profiles/natives.1.0.2.1.json',
        'profiles/natives.example.json',
        'plugins/hello.asi',
        'plugins/vise-luau.asi',
        'plugins/vise-menu.asi',
        'plugins/vise-vfs.asi',
        'scripts/reminder.luau',
        'scripts/vise_trainer.luau',
        'mods/README.txt',
        'mods/stream/README.txt'
    )
    foreach ($kf in $knownViseFiles) {
        [void]$filesToRemove.Add($kf)
    }

    # Also include bundle scripts/lib and scripts/examples filenames if bundle is present.
    foreach ($sub in @('scripts\lib', 'scripts\examples')) {
        $srcSub = Join-Path $BundleDir $sub
        if (Test-Path -LiteralPath $srcSub -PathType Container) {
            foreach ($bf in @(Get-ChildItem -LiteralPath $srcSub -Filter '*.luau' -File -ErrorAction SilentlyContinue)) {
                $rel = ($sub -replace '\\', '/') + '/' + $bf.Name
                [void]$filesToRemove.Add($rel)
            }
        }
    }

    # Filter to files that actually exist in targetDir AND never delete any .exe or traversal path.
    $existingTargets = [System.Collections.Generic.List[string]]::new()
    foreach ($rel in @($filesToRemove | Sort-Object)) {
        if ($rel -match '\.\.' -or [System.IO.Path]::IsPathRooted($rel)) { continue }
        if ($rel -match '\.exe$') { continue }
        $full = Join-Path $targetDir ($rel -replace '/', '\')
        if (Test-Path -LiteralPath $full -PathType Leaf) {
            $existingTargets.Add($rel)
        }
    }
    $hasManifest = Test-Path -LiteralPath $manifestPath -PathType Leaf

    if ($existingTargets.Count -eq 0 -and -not $hasManifest) {
        Write-Host ''
        Write-Warn "No VISE files were found in: $targetDir"
        Wait-ForEnter
        return
    }

    Write-Host ''
    Write-Host "  Target folder: $targetDir" -ForegroundColor White
    Write-Host "  VISE files to remove ($($existingTargets.Count)):" -ForegroundColor Yellow
    foreach ($rel in $existingTargets) {
        Write-Host "    - $rel" -ForegroundColor DarkGray
    }
    Write-Host ''
    Write-Host '  Your runner .exe, game saves, and custom mods/scripts/plugins will NOT be touched.' -ForegroundColor Green
    $confirm = Read-PromptLine '  Proceed with uninstalling VISE? [y/N]: '
    if ($null -eq $confirm -or $confirm.Trim() -notmatch '^[Yy]') {
        Write-Info 'Uninstall cancelled.'
        Wait-ForEnter
        return
    }

    $removedCount = 0
    try {
        foreach ($rel in $existingTargets) {
            $full = Join-Path $targetDir ($rel -replace '/', '\')
            if (Test-Path -LiteralPath $full -PathType Leaf) {
                Remove-Item -LiteralPath $full -Force
                $removedCount++
            }
        }
        if ($hasManifest -and (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
            Remove-Item -LiteralPath $manifestPath -Force
        }

        # Restore pre-existing non-VISE xinput1_4.dll if installer backed one up.
        $xinputBak = Join-Path $targetDir 'xinput1_4.dll.pre-vise.bak'
        if ($restoreXinputBackup -and (Test-Path -LiteralPath $xinputBak -PathType Leaf)) {
            Move-Item -LiteralPath $xinputBak -Destination (Join-Path $targetDir 'xinput1_4.dll') -Force
            Write-Ok 'Restored pre-existing xinput1_4.dll from backup.'
        }

        # Remove VISE directories ONLY if completely empty (never touch user files!).
        $dirsToPrune = @(
            'mods\stream',
            'mods',
            'scripts\lib',
            'scripts\examples',
            'scripts',
            'plugins',
            'profiles'
        )
        $keptNonEmpty = [System.Collections.Generic.List[string]]::new()
        foreach ($d in $dirsToPrune) {
            $fullDir = Join-Path $targetDir $d
            if (Test-Path -LiteralPath $fullDir -PathType Container) {
                $children = @(Get-ChildItem -LiteralPath $fullDir -Force -ErrorAction SilentlyContinue)
                if ($children.Count -eq 0) {
                    Remove-Item -LiteralPath $fullDir -Force
                } else {
                    $keptNonEmpty.Add($d)
                }
            }
        }

        Write-Host ''
        Write-Host '  ====================================================================' -ForegroundColor Green
        Write-Host "   VISE UNINSTALLED CLEANLY! ($removedCount file(s) removed)" -ForegroundColor Green
        Write-Host '  ====================================================================' -ForegroundColor Green
        if ($keptNonEmpty.Count -gt 0) {
            Write-Info "Kept non-empty folder(s) containing your custom files: $($keptNonEmpty -join ', ')"
        }
        Write-Host '  Runner executable and saves were left completely untouched.' -ForegroundColor Gray
    } catch {
        Write-Host ''
        Write-Err "Uninstall encountered an error: $($_.Exception.Message)"
        Write-Host '      Make sure your runner is closed and try again.' -ForegroundColor Yellow
    }

    Wait-ForEnter
}

# ---------------------------------------------------------------------------
# Main Menu Loop
# ---------------------------------------------------------------------------
while ($true) {
    Show-Banner

    if (-not (Test-BundleReady)) {
        Write-Warn 'Bundle DLLs not found next to Install-VISE.cmd.'
        Write-Host '      Extract the ENTIRE ZIP archive before choosing [1] Install.' -ForegroundColor Yellow
        Write-Host ''
    }

    Write-Host '  What would you like to do?' -ForegroundColor White
    Write-Host ''
    Write-Host '    [1] Install / Update VISE        (1-Click setup into your runner folder)' -ForegroundColor Green
    Write-Host '    [2] Uninstall VISE               (Clean removal; keeps runner & saves)' -ForegroundColor Yellow
    Write-Host '    [3] Open VISE Fluxer Community   (https://fluxer.gg/qVj9nZUv)' -ForegroundColor Cyan
    Write-Host '    [4] Open VISE Native DB          (https://letilav0.github.io/VISE/)' -ForegroundColor Cyan
    Write-Host '    [0] Exit' -ForegroundColor DarkGray
    Write-Host ''

    $choice = Read-PromptLine '  Select an option [1-4, 0 to exit]: '
    if ($null -eq $choice) {
        break
    }

    switch ($choice.Trim()) {
        '1' { Invoke-InstallVise }
        '2' { Invoke-UninstallVise }
        '3' {
            Open-UrlSafe -Url $FLUXER_URL -Label 'VISE Fluxer Community'
            Wait-ForEnter
        }
        '4' {
            Open-UrlSafe -Url $NATIVE_DB_URL -Label 'VISE Native DB'
            Wait-ForEnter
        }
        '0' { break }
        'q' { break }
        'Q' { break }
        default {
            Write-Warn "Unknown option '$choice'. Please enter 1, 2, 3, 4, or 0."
            Start-Sleep -Milliseconds 900
        }
    }

    if ($choice.Trim() -in @('0', 'q', 'Q')) {
        break
    }
}

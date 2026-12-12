<#
.SYNOPSIS
    Builds the Nintendo Switch port from your own decrypted 3DS game dump.

.DESCRIPTION
    Runs the self-contained build kit inside Docker Desktop (WSL2 backend) or
    Podman on Windows. Everything runs locally on your computer; nothing is
    uploaded.

.PARAMETER Dump
    Path to a decrypted .3ds, .cci, .cia, or .cxi dump of the game, or a folder
    containing code.bin, exheader.bin, romfs.bin, and exefs\.

.PARAMETER OutDir
    Output directory for the SD card layout (default: .\out). Copy
    OUT_DIR\sd\switch to your SD card's switch folder.

.EXAMPLE
    .\kit\build.ps1 "C:\dumps\sm3dl.3ds"

.EXAMPLE
    $env:JOBS = "8"; .\kit\build.ps1 "C:\dumps\sm3dl.3ds" "C:\out\sm3dl"
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [string]$Dump = "",

    [Parameter(Position = 1)]
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($Dump) -and -not [string]::IsNullOrWhiteSpace($env:KIT_ARG1)) {
    $Dump = $env:KIT_ARG1
}
if ([string]::IsNullOrWhiteSpace($OutDir) -and -not [string]::IsNullOrWhiteSpace($env:KIT_ARG2)) {
    $OutDir = $env:KIT_ARG2
}
$env:KIT_ARG1 = $null
$env:KIT_ARG2 = $null

$KitDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoDir = Split-Path -Parent $KitDir
$TitleName = if ($env:STARBOARD_TITLE_NAME) { $env:STARBOARD_TITLE_NAME } else { "Super Mario 3D Land" }
$TitleSlug = if ($env:STARBOARD_TITLE_SLUG) { $env:STARBOARD_TITLE_SLUG } else { "sm3dl" }
$SdDirPosix = if ($env:STARBOARD_SD_DIR) { $env:STARBOARD_SD_DIR.Replace("\", "/").Trim("/") } else { "switch/$TitleSlug" }
$SdDirRel = $SdDirPosix.Replace("/", "\")
$NroName = if ($env:STARBOARD_NRO_NAME) { $env:STARBOARD_NRO_NAME } else { "$TitleSlug.nro" }
$PluginName = if ($env:STARBOARD_PLUGIN_NAME) { $env:STARBOARD_PLUGIN_NAME } else { "${TitleSlug}_title_aot.so" }
$SdSubdirPosix = if ($SdDirPosix.StartsWith("switch/")) { $SdDirPosix.Substring(7) } else { $SdDirPosix }

# Starboard terminal theme (pure ASCII, PowerShell 5.1 compatible).
function Write-StarboardRule {
    if ($env:NO_COLOR -or [Console]::IsOutputRedirected) {
        Write-Host "  --------------------------------------------------"
        return
    }
    Write-Host "  " -NoNewline
    Write-Host "------------------" -ForegroundColor Red -NoNewline
    Write-Host "--------------" -ForegroundColor White -NoNewline
    Write-Host "------------------" -ForegroundColor Cyan
}

function Write-StarboardBanner([string]$Product, [string]$Subtitle) {
    if ($env:NO_COLOR -or [Console]::IsOutputRedirected) {
        Write-Host ""
        Write-Host "  *  STARBOARD [NX]  -  $Product"
        Write-StarboardRule
        if (-not [string]::IsNullOrWhiteSpace($Subtitle)) {
            Write-Host "  $Subtitle"
        }
        return
    }
    Write-Host ""
    Write-Host "  " -NoNewline
    Write-Host "*" -ForegroundColor Yellow -NoNewline
    Write-Host "  " -NoNewline
    Write-Host "STARBOARD" -ForegroundColor White -NoNewline
    Write-Host " [" -ForegroundColor DarkGray -NoNewline
    Write-Host "N" -ForegroundColor Cyan -NoNewline
    Write-Host "X" -ForegroundColor Red -NoNewline
    Write-Host "]  -  " -ForegroundColor DarkGray -NoNewline
    Write-Host $Product -ForegroundColor Cyan
    Write-StarboardRule
    if (-not [string]::IsNullOrWhiteSpace($Subtitle)) {
        Write-Host "  $Subtitle" -ForegroundColor DarkGray
    }
}

Write-StarboardBanner $TitleName "Switch Build Kit (runs locally; nothing is uploaded)"

# Detect launch via File Explorer double-click or drag-and-drop onto build.cmd
# so the window stays open at the end instead of closing before the user can read output.
function Test-LaunchedFromExplorer {
    try {
        $CurPid = $PID
        for ($i = 0; $i -lt 5; $i++) {
            $Proc = Get-CimInstance Win32_Process -Filter "ProcessId = $CurPid" -ErrorAction Stop
            if (-not $Proc -or -not $Proc.ParentProcessId) { break }
            $Parent = Get-CimInstance Win32_Process -Filter "ProcessId = $($Proc.ParentProcessId)" -ErrorAction Stop
            if (-not $Parent) { break }
            if ($Parent.Name -ieq "explorer.exe") { return $true }
            $CurPid = $Parent.ProcessId
        }
    } catch {}
    return $false
}

$LaunchedFromExplorer = Test-LaunchedFromExplorer

function Exit-Kit([int]$Code) {
    if ($LaunchedFromExplorer) {
        Write-Host ""
        try { Read-Host "Press Enter to close" | Out-Null } catch {}
    }
    exit $Code
}

if ([string]::IsNullOrWhiteSpace($Dump)) {
    if ([Environment]::UserInteractive -and -not [Console]::IsInputRedirected) {
        try {
            Add-Type -AssemblyName System.Windows.Forms -ErrorAction Stop
            $Owner = New-Object System.Windows.Forms.Form
            $Owner.TopMost = $true
            try {
                $Dialog = New-Object System.Windows.Forms.OpenFileDialog
                $Dialog.Title = "Select your decrypted 3DS game dump (.3ds, .cci, .cia, or .cxi)"
                $Dialog.Filter = "3DS game dumps (*.3ds;*.cci;*.cia;*.cxi)|*.3ds;*.cci;*.cia;*.cxi|All files (*.*)|*.*"
                if ($Dialog.ShowDialog($Owner) -eq [System.Windows.Forms.DialogResult]::OK) {
                    $Dump = $Dialog.FileName
                }
            } finally {
                $Owner.Dispose()
            }
        } catch {}
        if ([string]::IsNullOrWhiteSpace($Dump)) {
            $Dump = (Read-Host "Path to your decrypted dump (.3ds, .cci, .cia, .cxi, or folder)").Trim().Trim('"')
        }
    }
    if ([string]::IsNullOrWhiteSpace($Dump)) {
        [Console]::Error.WriteLine("Usage: kit\build.cmd <path-to-decrypted-dump> [out-dir]")
        Exit-Kit 2
    }
}

function Trim-NonRootTrailingSlash([string]$PathValue) {
    $Root = [System.IO.Path]::GetPathRoot($PathValue)
    if ($PathValue.Length -gt $Root.Length) {
        return $PathValue.TrimEnd('\', '/')
    }
    return $PathValue
}

if (-not (Test-Path -LiteralPath $Dump)) {
    [Console]::Error.WriteLine("No such file or folder: $Dump")
    Exit-Kit 2
}
$DumpPath = Trim-NonRootTrailingSlash ((Resolve-Path -LiteralPath $Dump).ProviderPath)

# Quick host-side pre-flight check before downloading/building the 1 GB container image.
$IsDumpDir = Test-Path -LiteralPath $DumpPath -PathType Container
$Ext = if ($IsDumpDir) { "" } else { [System.IO.Path]::GetExtension($DumpPath).ToLowerInvariant() }
if ($IsDumpDir) {
    foreach ($Req in @("code.bin", "exheader.bin", "romfs.bin")) {
        if (-not (Test-Path -LiteralPath (Join-Path $DumpPath $Req) -PathType Leaf)) {
            [Console]::Error.WriteLine("$DumpPath has no $Req")
            Exit-Kit 2
        }
    }
    if (-not (Test-Path -LiteralPath (Join-Path $DumpPath "exefs") -PathType Container)) {
        [Console]::Error.WriteLine("$DumpPath has no exefs\ folder")
        Exit-Kit 2
    }
} else {
    if ($Ext -in @(".zip", ".7z", ".rar", ".gz", ".tar", ".xz")) {
        [Console]::Error.WriteLine("$([System.IO.Path]::GetFileName($DumpPath)) is a compressed archive; extract it first (the kit needs a decrypted .3ds, .cci, .cia, .cxi, or folder).")
        Exit-Kit 2
    }
}
if ($env:SKIP_PREFLIGHT -ne "1") {
    $PyExe = $null
    $PyPrefix = @()
    foreach ($Cand in @(
        @{ Exe = "py"; Prefix = @("-3") },
        @{ Exe = "python"; Prefix = @() },
        @{ Exe = "python3"; Prefix = @() }
    )) {
        $CmdInfo = Get-Command $Cand.Exe -ErrorAction SilentlyContinue
        if ($null -eq $CmdInfo -or $CmdInfo.Source -like "*\WindowsApps\*") { continue }
        $PrevEap = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        $ProbeArgs = $Cand.Prefix + @("-I", "-c", "import sys; raise SystemExit(0 if sys.version_info >= (3, 9) else 1)")
        & $CmdInfo.Source @ProbeArgs *> $null
        $ProbeOk = ($LASTEXITCODE -eq 0)
        $ErrorActionPreference = $PrevEap
        if ($ProbeOk) {
            $PyExe = $CmdInfo.Source
            $PyPrefix = $Cand.Prefix
            break
        }
    }
    if ($null -ne $PyExe) {
        $PrevEap = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        $PyArgs = $PyPrefix + @("-I", (Join-Path $KitDir "extract_dump.py"), "--check-only", $DumpPath)
        & $PyExe @PyArgs
        $PyRc = $LASTEXITCODE
        $ErrorActionPreference = $PrevEap
        if ($PyRc -ne 0) {
            Exit-Kit 2
        }
    } elseif ($Ext -eq ".cia") {
        # Minimal pure-PowerShell CIA encryption check (no keys, no decryption).
        try {
            $Fs = [System.IO.File]::OpenRead($DumpPath)
            try {
                if ($Fs.Length -lt 0x20) {
                    [Console]::Error.WriteLine("The .cia file is truncated (smaller than a CIA header).")
                    Exit-Kit 2
                }
                $Hdr = New-Object byte[] 0x20
                [void]$Fs.Read($Hdr, 0, 0x20)
                $HdrSize = [long][BitConverter]::ToUInt32($Hdr, 0)
                $CertSize = [long][BitConverter]::ToUInt32($Hdr, 8)
                $TicketSize = [long][BitConverter]::ToUInt32($Hdr, 12)
                $Align64 = { param([long]$v) ($v + [long]63) -band (-bnot [long]63) }
                $TmdOff = & $Align64 ((& $Align64 ((& $Align64 $HdrSize) + $CertSize)) + $TicketSize)
                if ($TmdOff + 4 -le $Fs.Length) {
                    [void]$Fs.Seek($TmdOff, [System.IO.SeekOrigin]::Begin)
                    $SigBytes = New-Object byte[] 4
                    [void]$Fs.Read($SigBytes, 0, 4)
                    [Array]::Reverse($SigBytes)
                    $SigType = [BitConverter]::ToUInt32($SigBytes, 0)
                    $SigMap = @{
                        [uint32]0x10000 = 0x23C
                        [uint32]0x10001 = 0x13C
                        [uint32]0x10002 = 0x7C
                        [uint32]0x10003 = 0x23C
                        [uint32]0x10004 = 0x13C
                        [uint32]0x10005 = 0x7C
                    }
                    if ($SigMap.ContainsKey($SigType)) {
                        $ChunkOff = $TmdOff + [long]4 + [long]$SigMap[$SigType] + [long]0xC4 + [long](64 * 0x24)
                        if ($ChunkOff + 8 -le $Fs.Length) {
                            [void]$Fs.Seek($ChunkOff, [System.IO.SeekOrigin]::Begin)
                            $Chunk = New-Object byte[] 8
                            [void]$Fs.Read($Chunk, 0, 8)
                            $ContentType = ([int]$Chunk[6] -shl 8) -bor [int]$Chunk[7]
                            if (($ContentType -band 1) -ne 0) {
                                [Console]::Error.WriteLine("This .cia is encrypted; the kit needs a decrypted dump (see kit/README.md).")
                                Exit-Kit 2
                            }
                        }
                    }
                }
            } finally {
                $Fs.Dispose()
            }
        } catch {}
    } elseif ($Ext -in @(".3ds", ".cci", ".cxi")) {
        # Minimal pure-PowerShell NCSD/NCCH encryption check (no keys, no decryption).
        try {
            $Fs = [System.IO.File]::OpenRead($DumpPath)
            try {
                if ($Fs.Length -lt 0x200) {
                    [Console]::Error.WriteLine("The $Ext file is truncated (smaller than a header).")
                    Exit-Kit 2
                }
                $Hdr = New-Object byte[] 0x200
                [void]$Fs.Read($Hdr, 0, 0x200)
                $Magic = [System.Text.Encoding]::ASCII.GetString($Hdr, 0x100, 4)
                $NcchOff = [long]-1
                if ($Magic -eq "NCSD") {
                    $PartUnits = [BitConverter]::ToUInt32($Hdr, 0x120)
                    $PartSizeUnits = [BitConverter]::ToUInt32($Hdr, 0x124)
                    if ($PartSizeUnits -gt 0) { $NcchOff = [long]$PartUnits * [long]0x200 }
                } elseif ($Magic -eq "NCCH") {
                    $NcchOff = [long]0
                } else {
                    [Console]::Error.WriteLine("$([System.IO.Path]::GetFileName($DumpPath)) is not a recognised 3DS .3ds/.cci/.cxi image (see kit/README.md).")
                    Exit-Kit 2
                }
                if ($NcchOff -ge 0 -and ($NcchOff + [long]0x200) -le $Fs.Length) {
                    [void]$Fs.Seek($NcchOff, [System.IO.SeekOrigin]::Begin)
                    $Ncch = New-Object byte[] 0x200
                    [void]$Fs.Read($Ncch, 0, 0x200)
                    if ([System.Text.Encoding]::ASCII.GetString($Ncch, 0x100, 4) -eq "NCCH") {
                        # Match ctr_rom.py: check RomFS IVFC magic so plaintext dumps that retain
                        # legacy crypto header flags are accepted while encrypted dumps fail fast.
                        $RomfsUnits = [BitConverter]::ToUInt32($Ncch, 0x1B0)
                        $RomfsSizeUnits = [BitConverter]::ToUInt32($Ncch, 0x1B4)
                        if ($RomfsUnits -gt 0 -and $RomfsSizeUnits -gt 0) {
                            $RomfsOff = $NcchOff + ([long]$RomfsUnits * [long]0x200)
                            if (($RomfsOff + [long]4) -le $Fs.Length) {
                                [void]$Fs.Seek($RomfsOff, [System.IO.SeekOrigin]::Begin)
                                $Ivfc = New-Object byte[] 4
                                [void]$Fs.Read($Ivfc, 0, 4)
                                if ([System.Text.Encoding]::ASCII.GetString($Ivfc, 0, 4) -ne "IVFC") {
                                    [Console]::Error.WriteLine("This $Ext dump is encrypted (RomFS is not decrypted); the kit needs a decrypted dump (see kit/README.md).")
                                    Exit-Kit 2
                                }
                            }
                        }
                    }
                }
            } finally {
                $Fs.Dispose()
            }
        } catch {}
    }
}

if ([string]::IsNullOrWhiteSpace($OutDir)) {
    # Double-clicking or dragging onto kit\build.cmd from File Explorer may start in kit\ or
    # System32; place default out\ in the repository root so README instructions always match.
    if ($LaunchedFromExplorer) {
        $OutFull = Join-Path $RepoDir "out"
    } else {
        $OutFull = Join-Path (Get-Location).Path "out"
    }
} elseif ([System.IO.Path]::IsPathRooted($OutDir)) {
    $OutFull = [System.IO.Path]::GetFullPath($OutDir)
} else {
    $OutFull = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutDir))
}
$OutFull = Trim-NonRootTrailingSlash $OutFull
[void][System.IO.Directory]::CreateDirectory($OutFull)

# Disk: the image (~3 GB), game files (~0.6 GB), and build (~3 GB).
$MinFreeGb = if ($env:KIT_MIN_FREE_GB -match '^\d+$') { [int]$env:KIT_MIN_FREE_GB } else { 8 }
try {
    $DriveRoot = [System.IO.Path]::GetPathRoot($OutFull)
    $DriveInfo = New-Object System.IO.DriveInfo($DriveRoot)
    $FreeGb = [int]([math]::Floor($DriveInfo.AvailableFreeSpace / 1GB))
    if ($FreeGb -lt $MinFreeGb) {
        [Console]::Error.WriteLine("Only $FreeGb GB free where the output goes ($OutFull); the kit needs about $MinFreeGb GB.")
        Exit-Kit 2
    }
} catch {
    # Skip free-space check on non-standard / UNC paths.
}

# Native container commands frequently write status or probe errors to stderr;
# check $LASTEXITCODE explicitly rather than letting Windows PowerShell 5.1
# turn stderr into a terminating NativeCommandError.
$ErrorActionPreference = "Continue"

$Runtime = $null
$InstalledRuntime = $null
$Candidates = if (-not [string]::IsNullOrWhiteSpace($env:CONTAINER_ENGINE)) {
    @($env:CONTAINER_ENGINE)
} else {
    @("docker", "podman")
}
foreach ($Cand in $Candidates) {
    if (Get-Command $Cand -ErrorAction SilentlyContinue) {
        if ($null -eq $InstalledRuntime) { $InstalledRuntime = $Cand }
        & $Cand info *> $null
        if ($LASTEXITCODE -eq 0) {
            $Runtime = $Cand
            break
        }
    }
}
if ($null -eq $Runtime) {
    if ($null -ne $InstalledRuntime) {
        [Console]::Error.WriteLine("$InstalledRuntime is installed, but its engine is not running. Start Docker Desktop (or Podman) first.")
    } elseif (-not [string]::IsNullOrWhiteSpace($env:CONTAINER_ENGINE)) {
        [Console]::Error.WriteLine("CONTAINER_ENGINE=$($env:CONTAINER_ENGINE) is not installed.")
    } else {
        [Console]::Error.WriteLine("This kit needs Docker Desktop (WSL2 backend) or Podman. See kit/README.md.")
    }
    Exit-Kit 2
}
if ($Runtime -eq "docker") {
    $DockerOs = (& $Runtime info --format "{{.OSType}}" 2>$null | Out-String).Trim().ToLowerInvariant()
    if ($DockerOs -eq "windows") {
        [Console]::Error.WriteLine("Docker Desktop is set to Windows containers. Right-click the Docker tray icon and select 'Switch to Linux containers...', then try again.")
        Exit-Kit 2
    }
}

# Parallel jobs: one per thread, capped at one per 1.5 GB of container VM memory
# (falling back to Windows host memory if the container engine does not report it).
$JobsVal = $env:JOBS
if ([string]::IsNullOrWhiteSpace($JobsVal)) {
    $Threads = [Environment]::ProcessorCount
    $MemMb = 8192
    $VmInfo = ""
    if ($Runtime -eq "podman") {
        $VmInfo = (& $Runtime info --format "{{.Host.MemTotal}} {{.Host.CPUs}}" 2>$null | Out-String).Trim()
    }
    if ([string]::IsNullOrWhiteSpace($VmInfo)) {
        $VmInfo = (& $Runtime info --format "{{.MemTotal}} {{.NCPU}}" 2>$null | Out-String).Trim()
    }
    if ($VmInfo -match '^(\d+)\s+(\d+)$') {
        $MemMb = [int]([math]::Floor([double]$Matches[1] / 1048576))
        $Threads = [int]$Matches[2]
    } else {
        try {
            $OsInfo = Get-CimInstance Win32_OperatingSystem -ErrorAction Stop
            $MemMb = [int]([math]::Floor($OsInfo.FreePhysicalMemory / 1024))
        } catch {}
    }
    if ($Threads -lt 1) { $Threads = 1 }
    $ByMem = [int]([math]::Floor($MemMb / 1536))
    if ($ByMem -lt 1) { $ByMem = 1 }
    $JobsVal = [string]([math]::Min($Threads, $ByMem))
    Write-Host "Using $JobsVal parallel jobs ($Threads threads, $([int]([math]::Floor($MemMb / 1024))) GB memory available; set `$env:JOBS to change)."
    if ($MemMb -lt 3584) {
        [Console]::Error.WriteLine("Warning: only $([int]([math]::Floor($MemMb / 1024))) GB of container memory available; compiling the largest game pieces can run out of memory.")
        [Console]::Error.WriteLine("         Raise your Docker Desktop / WSL2 memory limit to at least 6-8 GB if the build is killed (see kit/README.md).")
    }
}

$Ms = New-Object System.IO.MemoryStream
$ContainerfileBytes = [System.IO.File]::ReadAllBytes((Join-Path $KitDir "Containerfile"))
$FetchDepsBytes = [System.IO.File]::ReadAllBytes((Join-Path $KitDir "fetch-deps.sh"))
$Ms.Write($ContainerfileBytes, 0, $ContainerfileBytes.Length)
$Ms.Write($FetchDepsBytes, 0, $FetchDepsBytes.Length)
$Sha = [System.Security.Cryptography.SHA256]::Create()
$KitHash = ([System.BitConverter]::ToString($Sha.ComputeHash($Ms.ToArray())) -replace "-", "").ToLowerInvariant().Substring(0, 12)
$Sha.Dispose()
$Ms.Dispose()
$Image = if ($env:IMAGE) { $env:IMAGE } else { "sm3dl-kit:2-$KitHash" }

$HostArch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
$PlatArgs = if ($HostArch -and $HostArch -ne "AMD64") { @("--platform", "linux/amd64") } else { @() }

$NeedBuild = ($env:REBUILD_IMAGE -eq "1")
if (-not $NeedBuild) {
    $PrevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $Runtime image inspect $Image *> $null
    $InspectExit = $LASTEXITCODE
    $ErrorActionPreference = $PrevEap
    if ($InspectExit -ne 0) { $NeedBuild = $true }
}
if ($NeedBuild) {
    Write-Host "Preparing the build container (the first time this downloads devkitPro's toolchain, about 1 GB)..."
    $PrevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    if ($env:KIT_QUIET_BUILD -eq "1") {
        $BuildArgs = @("build") + $PlatArgs + @("-q", "-f", (Join-Path $KitDir "Containerfile"), "-t", $Image, $KitDir)
        & $Runtime @BuildArgs | Out-Null
    } else {
        $BuildArgs = @("build") + $PlatArgs + @("-f", (Join-Path $KitDir "Containerfile"), "-t", $Image, $KitDir)
        & $Runtime @BuildArgs
    }
    $ImgBuildExit = $LASTEXITCODE
    $ErrorActionPreference = $PrevEap
    if ($ImgBuildExit -ne 0) {
        Exit-Kit $ImgBuildExit
    }
}

# Host-native Rust translation, as kit/build.sh does: when a runnable
# sm3dl-aot-gen is on this computer (or cargo is installed to build it once from
# starboard-recomp), the game code is translated here into OUT\.work\cpp before
# the container runs, and the container uses those shards after checking the
# code.bin hash. The kit image has no translator of its own: without this step
# it needs the one in the downloaded prebuilt runtime. HOST_RUST_AOT=0 skips it.
$HostAotCodeSha256 = ""
$HostAotGenSha256 = ""
$OnWindowsHost = ($null -eq $IsWindows) -or $IsWindows
$ExeSuffix = if ($OnWindowsHost) { ".exe" } else { "" }
$RecompWs = $env:STARBOARD_RECOMP_DIR
if ([string]::IsNullOrWhiteSpace($RecompWs)) {
    $SiblingWs = Join-Path (Split-Path -Parent $RepoDir) "starboard-recomp"
    if (Test-Path -LiteralPath (Join-Path $SiblingWs "Cargo.toml") -PathType Leaf) {
        $RecompWs = $SiblingWs
    }
}
$ReleaseDir = if ([string]::IsNullOrWhiteSpace($RecompWs)) { "" } else { Join-Path (Join-Path $RecompWs "target") "release" }
$WantSampleProfile = $env:SM3DL_AOT_SAMPLE_PROFILE -in @("1", "true", "TRUE", "yes", "YES", "on", "ON")
if ($env:HOST_RUST_AOT -ne "0" -and ([string]::IsNullOrEmpty($env:WHOLE_AOT_ASM_MODE) -or $env:WHOLE_AOT_ASM_MODE -eq "all")) {
    $HostAotGen = $null
    $AotCandidates = @()
    if (-not [string]::IsNullOrWhiteSpace($env:HOST_SM3DL_AOT_GEN)) { $AotCandidates += $env:HOST_SM3DL_AOT_GEN }
    if ($ReleaseDir) { $AotCandidates += (Join-Path $ReleaseDir "sm3dl-aot-gen$ExeSuffix") }
    foreach ($Cand in $AotCandidates) {
        if (-not (Test-Path -LiteralPath $Cand -PathType Leaf)) { continue }
        $CandHelp = (& $Cand --help 2>&1 | Out-String)
        if ($LASTEXITCODE -ne 0) { continue }
        if ($WantSampleProfile -and -not $CandHelp.Contains("--aot-sample-profile")) { continue }
        $HostAotGen = $Cand
        break
    }
    if ($null -eq $HostAotGen -and $ReleaseDir -and (Test-Path -LiteralPath (Join-Path $RecompWs "Cargo.toml") -PathType Leaf) -and (Get-Command cargo -ErrorAction SilentlyContinue)) {
        Write-Host "Building the Rust translator once on this computer (cargo build --release)..."
        & cargo build --release --quiet --manifest-path (Join-Path $RecompWs "Cargo.toml") --bin sm3dl-aot-gen --bin starboard-kit-tools
        $BuiltAotGen = Join-Path $ReleaseDir "sm3dl-aot-gen$ExeSuffix"
        if ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $BuiltAotGen -PathType Leaf)) {
            $HostAotGen = $BuiltAotGen
        }
    }
    $HostKitTools = $null
    $KitToolsCandidates = @()
    if (-not [string]::IsNullOrWhiteSpace($env:HOST_STARBOARD_KIT_TOOLS)) { $KitToolsCandidates += $env:HOST_STARBOARD_KIT_TOOLS }
    if ($ReleaseDir) { $KitToolsCandidates += (Join-Path $ReleaseDir "starboard-kit-tools$ExeSuffix") }
    foreach ($Cand in $KitToolsCandidates) {
        if (Test-Path -LiteralPath $Cand -PathType Leaf) {
            $HostKitTools = $Cand
            break
        }
    }
    $WorkDir = Join-Path $OutFull ".work"
    $WorkGame = Join-Path $WorkDir "game"
    $HostCode = $null
    $HostExh = $null
    if ($null -ne $HostAotGen) {
        if ($IsDumpDir) {
            $HostCode = Join-Path $DumpPath "code.bin"
            $HostExh = Join-Path $DumpPath "exheader.bin"
        } elseif ((Test-Path -LiteralPath (Join-Path $WorkGame "code.bin") -PathType Leaf) -and (Test-Path -LiteralPath (Join-Path $WorkGame "exheader.bin") -PathType Leaf)) {
            $HostCode = Join-Path $WorkGame "code.bin"
            $HostExh = Join-Path $WorkGame "exheader.bin"
        } elseif ($null -ne $HostKitTools) {
            $SupportedJson = Join-Path $KitDir "supported.json"
            if ($env:STARBOARD_SUPPORTED_JSON -and (Test-Path -LiteralPath $env:STARBOARD_SUPPORTED_JSON -PathType Leaf)) {
                $SupportedJson = (Resolve-Path -LiteralPath $env:STARBOARD_SUPPORTED_JSON).ProviderPath
            }
            [void][System.IO.Directory]::CreateDirectory($WorkGame)
            Write-Host "Extracting the dump on this computer (starboard-kit-tools)..."
            & $HostKitTools extract-dump --supported $SupportedJson $DumpPath $WorkGame
            if ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath (Join-Path $WorkGame "code.bin") -PathType Leaf) -and (Test-Path -LiteralPath (Join-Path $WorkGame "exheader.bin") -PathType Leaf)) {
                $HostCode = Join-Path $WorkGame "code.bin"
                $HostExh = Join-Path $WorkGame "exheader.bin"
            }
        }
    }
    if ($null -ne $HostAotGen -and $null -ne $HostCode) {
        $CppDir = Join-Path $WorkDir "cpp"
        [void][System.IO.Directory]::CreateDirectory($CppDir)
        $HostThreads = [string][Environment]::ProcessorCount
        $Shards = if ($env:WHOLE_AOT_SHARDS -match '^\d+$') { $env:WHOLE_AOT_SHARDS } else { "16" }
        $AotArgs = @("--code", $HostCode, "--exheader", $HostExh, "--profile", "title", "--write-program-dir", $WorkDir, "--shards", $Shards, "--jobs", $HostThreads)
        if ($WantSampleProfile) { $AotArgs += "--aot-sample-profile" }
        if ($env:STARBOARD_GAME_CONFIG -and (Test-Path -LiteralPath $env:STARBOARD_GAME_CONFIG -PathType Leaf)) {
            $AotArgs += @("--game-config", (Resolve-Path -LiteralPath $env:STARBOARD_GAME_CONFIG).ProviderPath)
        }
        $AotArgs += @("--out-dir", $CppDir)
        Write-Host "Running the Rust translator on this computer ($HostThreads threads)..."
        & $HostAotGen @AotArgs
        if ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath (Join-Path $CppDir "sm3dl_whole_aot_generated.cpp") -PathType Leaf) -and (Test-Path -LiteralPath (Join-Path $CppDir "sm3dl_whole_aot_shard_00.o") -PathType Leaf)) {
            $HostAotCodeSha256 = (Get-FileHash -LiteralPath $HostCode -Algorithm SHA256).Hash.ToLowerInvariant()
            # which translator binary made these shards, for logs/build-info.txt
            $HostAotGenSha256 = (Get-FileHash -LiteralPath $HostAotGen -Algorithm SHA256).Hash.ToLowerInvariant()
        } else {
            [Console]::Error.WriteLine("The translator on this computer failed; the container's step runs instead.")
        }
    } elseif ($null -eq $HostAotGen) {
        Write-Host "No Rust translator on this computer: the build uses the one in the prebuilt runtime download."
        Write-Host "To translate here (needed after changing the runtime sources), install Rust from https://rustup.rs."
    }
}

# As kit/build.sh: a Podman machine (Hyper-V provider on Windows, macOS) runs Fedora CoreOS with
# SELinux enforcing, and without this the container may not read the mounted repo (bash:
# /repo/kit/inside.sh: Permission denied). Docker ignores it where SELinux is off.
$RunArgs = @("run", "--rm", "--security-opt", "label=disable") + $PlatArgs + @(
    "-v", "${RepoDir}:/repo:ro",
    "-v", "${OutFull}:/out",
    "-e", "STARBOARD_BANNER_SHOWN=1",
    "-e", "HOME=/out/.work/home",
    "-e", "HOST_OUT_DISPLAY=$OutFull",
    "-e", "JOBS=$JobsVal"
)
if (-not [string]::IsNullOrEmpty($env:NO_COLOR)) {
    $RunArgs += @("-e", "NO_COLOR=$($env:NO_COLOR)")
} elseif (-not [Console]::IsOutputRedirected) {
    $RunArgs += @("-e", "FORCE_COLOR=1")
}

if (Test-Path -LiteralPath $DumpPath -PathType Container) {
    $RunArgs += @("-v", "${DumpPath}:/dump:ro")
    $ContainerDump = "/dump"
} else {
    $DumpParent = Split-Path -Parent $DumpPath
    $DumpLeaf = Split-Path -Leaf $DumpPath
    $RunArgs += @("-v", "${DumpParent}:/dump:ro")
    $ContainerDump = "/dump/$DumpLeaf"
}

foreach ($VarName in @(
    "NO_PREBUILT",
    "PREBUILT_URL",
    "PREBUILT_SHA256",
    "PREBUILT_IGNORE_FINGERPRINT",
    "PROFILE_URL",
    "PROFILE_SHA256",
    "KIT_ALLOW_NO_PROFILE",
    "WHOLE_AOT_EXTRA_FLAGS",
    "WHOLE_AOT_PCH",
    "WHOLE_AOT_GCSE_MEMORY_KB",
    "WHOLE_AOT_COLD_OPT_LEVEL",
    "WHOLE_AOT_COLD_SHARD_START",
    "WHOLE_AOT_ASM_MODE",
    "WHOLE_AOT_HOT_SHARDS",
    "WHOLE_AOT_MAX_HOT_FUNCTIONS",
    "WHOLE_AOT_SHARDS",
    "SM3DL_AOT_SAMPLE_PROFILE",
    "PLUGIN_MODE",
    "SWITCH_RELEASE_MANIFEST_URL",
    "SWITCH_NRO_SHA256",
    "STARBOARD_TITLE_NAME",
    "STARBOARD_TITLE_SLUG",
    "STARBOARD_SD_DIR",
    "STARBOARD_NRO_NAME",
    "STARBOARD_PLUGIN_NAME",
    "STARBOARD_MANIFEST_NAME"
)) {
    $Val = [Environment]::GetEnvironmentVariable($VarName)
    if ($null -ne $Val -and $Val -ne "") {
        $RunArgs += @("-e", "${VarName}=${Val}")
    }
}

if ($env:PREBUILT_DIR) {
    if (-not (Test-Path -LiteralPath $env:PREBUILT_DIR -PathType Container)) {
        [Console]::Error.WriteLine("No such prebuilt runtime folder: $($env:PREBUILT_DIR)")
        Exit-Kit 2
    }
    $PrebuiltFull = Trim-NonRootTrailingSlash ((Resolve-Path -LiteralPath $env:PREBUILT_DIR).ProviderPath)
    $RunArgs += @("-v", "${PrebuiltFull}:/prebuilt:ro", "-e", "PREBUILT_DIR=/prebuilt")
}

if ($env:PROFILE_DIR) {
    if (-not (Test-Path -LiteralPath $env:PROFILE_DIR -PathType Container)) {
        [Console]::Error.WriteLine("No such PGO profile folder: $($env:PROFILE_DIR)")
        Exit-Kit 2
    }
    $ProfileDirFull = Trim-NonRootTrailingSlash ((Resolve-Path -LiteralPath $env:PROFILE_DIR).ProviderPath)
    $RunArgs += @("-v", "${ProfileDirFull}:/pgo-profile:ro", "-e", "PROFILE_DIR=/pgo-profile")
}

if ($env:PROFILE_ARCHIVE) {
    if (-not (Test-Path -LiteralPath $env:PROFILE_ARCHIVE -PathType Leaf)) {
        [Console]::Error.WriteLine("No such PGO profile archive: $($env:PROFILE_ARCHIVE)")
        Exit-Kit 2
    }
    $ProfileArchFull = (Resolve-Path -LiteralPath $env:PROFILE_ARCHIVE).ProviderPath
    $RunArgs += @("-v", "${ProfileArchFull}:/pgo-profile.tar.zst:ro", "-e", "PROFILE_ARCHIVE=/pgo-profile.tar.zst")
}

if ($env:SWITCH_NRO) {
    if (-not (Test-Path -LiteralPath $env:SWITCH_NRO -PathType Leaf)) {
        [Console]::Error.WriteLine("No such Switch runtime NRO: $($env:SWITCH_NRO)")
        Exit-Kit 2
    }
    $SwitchNroFull = (Resolve-Path -LiteralPath $env:SWITCH_NRO).ProviderPath
    $RunArgs += @("-v", "${SwitchNroFull}:/switch-runtime.nro:ro", "-e", "SWITCH_NRO=/switch-runtime.nro")
}

if ($env:SWITCH_RELEASE_MANIFEST) {
    if (-not (Test-Path -LiteralPath $env:SWITCH_RELEASE_MANIFEST -PathType Leaf)) {
        [Console]::Error.WriteLine("No such Switch release manifest: $($env:SWITCH_RELEASE_MANIFEST)")
        Exit-Kit 2
    }
    $SwitchManFull = (Resolve-Path -LiteralPath $env:SWITCH_RELEASE_MANIFEST).ProviderPath
    $RunArgs += @("-v", "${SwitchManFull}:/switch-release.json:ro", "-e", "SWITCH_RELEASE_MANIFEST=/switch-release.json")
}

if ($env:STARBOARD_GAME_CONFIG) {
    if (-not (Test-Path -LiteralPath $env:STARBOARD_GAME_CONFIG -PathType Leaf)) {
        [Console]::Error.WriteLine("No such game config file: $($env:STARBOARD_GAME_CONFIG)")
        Exit-Kit 2
    }
    $GameCfgFull = (Resolve-Path -LiteralPath $env:STARBOARD_GAME_CONFIG).ProviderPath
    $RunArgs += @("-v", "${GameCfgFull}:/game-config.json:ro", "-e", "STARBOARD_GAME_CONFIG=/game-config.json")
}

if ($env:STARBOARD_SUPPORTED_JSON) {
    if (-not (Test-Path -LiteralPath $env:STARBOARD_SUPPORTED_JSON -PathType Leaf)) {
        [Console]::Error.WriteLine("No such supported.json file: $($env:STARBOARD_SUPPORTED_JSON)")
        Exit-Kit 2
    }
    $SupportedFull = (Resolve-Path -LiteralPath $env:STARBOARD_SUPPORTED_JSON).ProviderPath
    $RunArgs += @("-v", "${SupportedFull}:/supported.json:ro", "-e", "STARBOARD_SUPPORTED_JSON=/supported.json")
}

if ($env:STARBOARD_CONFIG_DEFAULTS_DIR) {
    if (-not (Test-Path -LiteralPath $env:STARBOARD_CONFIG_DEFAULTS_DIR -PathType Container)) {
        [Console]::Error.WriteLine("No such config-defaults folder: $($env:STARBOARD_CONFIG_DEFAULTS_DIR)")
        Exit-Kit 2
    }
    $CfgDefaultsFull = Trim-NonRootTrailingSlash ((Resolve-Path -LiteralPath $env:STARBOARD_CONFIG_DEFAULTS_DIR).ProviderPath)
    $RunArgs += @("-v", "${CfgDefaultsFull}:/config-defaults:ro", "-e", "STARBOARD_CONFIG_DEFAULTS_DIR=/config-defaults")
}

if ($HostAotCodeSha256) {
    $RunArgs += @("-e", "SM3DL_HOST_AOT_CODE_SHA256=$HostAotCodeSha256", "-e", "SM3DL_HOST_AOT_GEN_SHA256=$HostAotGenSha256")
}

$RunArgs += @($Image, "bash", "/repo/kit/inside.sh", $ContainerDump, "/out")

$PrevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $Runtime @RunArgs
$BuildExit = $LASTEXITCODE
$ErrorActionPreference = $PrevEap

if ($BuildExit -eq 0 -and $env:SEND_TO) {
    $NroDir = if ($SdDirRel -eq "switch\sm3dl") { Join-Path $OutFull "sd\switch\sm3dl" } else { Join-Path $OutFull "sd\$SdDirRel" }
    $NroFile = Join-Path $NroDir $NroName
    if (-not (Test-Path -LiteralPath $NroFile -PathType Leaf)) {
        [Console]::Error.WriteLine("Built program not found for SEND_TO: $NroFile")
        Exit-Kit 2
    }
    $RemotePath = if ($env:SEND_PATH) { $env:SEND_PATH.Replace("\", "/").TrimStart("/") } else { "$SdSubdirPosix/$NroName" }
    if ([string]::IsNullOrWhiteSpace($RemotePath) -or ("/$RemotePath/" -like "*/../*")) {
        [Console]::Error.WriteLine("Invalid SEND_PATH (must stay under sdmc:/switch/ without '..'): $RemotePath")
        Exit-Kit 2
    }
    $NxlinkRetries = if ($env:NXLINK_RETRIES -match '^\d+$') { $env:NXLINK_RETRIES } else { "10" }
    if ($env:PLUGIN_MODE -eq "1") {
        Write-Host "Note: SEND_TO transfers $NroName only. For a first-time PLUGIN_MODE=1 install, also copy"
        Write-Host "      $(Join-Path $NroDir "game\$PluginName") to sdmc:/$SdDirPosix/game/ on your SD card."
    }
    Write-Host "Sending $NroFile -> sdmc:/switch/$RemotePath via Homebrew Menu NetLoader (press Y)..."
    Write-Host "Warning: nx-hbmenu overwrites the target file in place and deletes it if Wi-Fi drops (saves stay safe)."
    $SendArgs = @("run", "--rm") + $PlatArgs + @("--network", "host", "-v", "${NroDir}:/send:ro", $Image, "/opt/devkitpro/tools/bin/nxlink")
    if ($env:SEND_TO -ne "auto" -and $env:SEND_TO -ne "1") {
        $SendArgs += @("-a", $env:SEND_TO)
    } else {
        Write-Host "Note: UDP auto-discovery usually cannot cross Docker Desktop's VM; set `$env:SEND_TO = '192.168.x.x' if it times out."
    }
    $SendArgs += @("-p", $RemotePath, "-r", $NxlinkRetries, "/send/$NroName")
    $PrevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $Runtime @SendArgs
    $SendExit = $LASTEXITCODE
    $ErrorActionPreference = $PrevEap
    Exit-Kit $SendExit
}
Exit-Kit $BuildExit

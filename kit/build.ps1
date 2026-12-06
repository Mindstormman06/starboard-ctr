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
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$Dump,

    [Parameter(Position = 1)]
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$KitDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoDir = Split-Path -Parent $KitDir

if (-not (Test-Path -LiteralPath $Dump)) {
    [Console]::Error.WriteLine("No such file or folder: $Dump")
    exit 2
}
$DumpPath = (Resolve-Path -LiteralPath $Dump).Path

if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutFull = Join-Path (Get-Location).Path "out"
} elseif ([System.IO.Path]::IsPathRooted($OutDir)) {
    $OutFull = [System.IO.Path]::GetFullPath($OutDir)
} else {
    $OutFull = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutDir))
}
New-Item -ItemType Directory -Force -Path $OutFull | Out-Null

# Disk: the image (~3 GB), game files (~0.6 GB), and build (~3 GB).
try {
    $DriveRoot = [System.IO.Path]::GetPathRoot($OutFull)
    $DriveInfo = New-Object System.IO.DriveInfo($DriveRoot)
    $FreeGb = [int]([math]::Floor($DriveInfo.AvailableFreeSpace / 1GB))
    if ($FreeGb -lt 8) {
        [Console]::Error.WriteLine("Only $FreeGb GB free where the output goes ($OutFull); the kit needs about 8 GB.")
        exit 2
    }
} catch {
    # Skip free-space check on non-standard / UNC paths.
}

$Runtime = $null
if (Get-Command docker -ErrorAction SilentlyContinue) {
    $Runtime = "docker"
} elseif (Get-Command podman -ErrorAction SilentlyContinue) {
    $Runtime = "podman"
} else {
    [Console]::Error.WriteLine("This kit needs Docker Desktop (WSL2 backend) or Podman. See kit/README.md.")
    exit 2
}

# Native container commands frequently write status or probe errors to stderr;
# check $LASTEXITCODE explicitly rather than letting Windows PowerShell 5.1
# turn stderr into a terminating NativeCommandError.
$ErrorActionPreference = "Continue"
& $Runtime info *> $null
if ($LASTEXITCODE -ne 0) {
    [Console]::Error.WriteLine("$Runtime is installed, but its engine is not running. Start Docker Desktop (or Podman) first.")
    exit 2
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
    & $Runtime image inspect $Image *> $null
    if ($LASTEXITCODE -ne 0) { $NeedBuild = $true }
}
if ($NeedBuild) {
    Write-Host "Preparing the build container (the first time this downloads devkitPro's toolchain, about 1 GB)..."
    $BuildArgs = @("build") + $PlatArgs + @("-q", "-f", (Join-Path $KitDir "Containerfile"), "-t", $Image, $KitDir)
    & $Runtime @BuildArgs | Out-Null
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}

$RunArgs = @("run", "--rm") + $PlatArgs + @(
    "-v", "${RepoDir}:/repo:ro",
    "-v", "${OutFull}:/out",
    "-e", "HOME=/out/.work/home",
    "-e", "HOST_OUT_DISPLAY=$OutFull",
    "-e", "JOBS=$JobsVal"
)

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
    "WHOLE_AOT_PCH"
)) {
    $Val = [Environment]::GetEnvironmentVariable($VarName)
    if ($null -ne $Val -and $Val -ne "") {
        $RunArgs += @("-e", "${VarName}=${Val}")
    }
}

if ($env:PREBUILT_DIR) {
    if (-not (Test-Path -LiteralPath $env:PREBUILT_DIR -PathType Container)) {
        [Console]::Error.WriteLine("No such prebuilt runtime folder: $($env:PREBUILT_DIR)")
        exit 2
    }
    $PrebuiltFull = (Resolve-Path -LiteralPath $env:PREBUILT_DIR).Path
    $RunArgs += @("-v", "${PrebuiltFull}:/prebuilt:ro", "-e", "PREBUILT_DIR=/prebuilt")
}

if ($env:PROFILE_DIR) {
    if (-not (Test-Path -LiteralPath $env:PROFILE_DIR -PathType Container)) {
        [Console]::Error.WriteLine("No such PGO profile folder: $($env:PROFILE_DIR)")
        exit 2
    }
    $ProfileDirFull = (Resolve-Path -LiteralPath $env:PROFILE_DIR).Path
    $RunArgs += @("-v", "${ProfileDirFull}:/pgo-profile:ro", "-e", "PROFILE_DIR=/pgo-profile")
}

if ($env:PROFILE_ARCHIVE) {
    if (-not (Test-Path -LiteralPath $env:PROFILE_ARCHIVE -PathType Leaf)) {
        [Console]::Error.WriteLine("No such PGO profile archive: $($env:PROFILE_ARCHIVE)")
        exit 2
    }
    $ProfileArchFull = (Resolve-Path -LiteralPath $env:PROFILE_ARCHIVE).Path
    $RunArgs += @("-v", "${ProfileArchFull}:/pgo-profile.tar.zst:ro", "-e", "PROFILE_ARCHIVE=/pgo-profile.tar.zst")
}

$RunArgs += @($Image, "bash", "/repo/kit/inside.sh", $ContainerDump, "/out")

& $Runtime @RunArgs
exit $LASTEXITCODE

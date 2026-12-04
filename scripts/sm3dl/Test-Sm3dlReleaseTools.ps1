[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
& python -m unittest discover `
    (Join-Path $repoRoot "tools\sm3dl_release") -p "test_*.py" -v
exit $LASTEXITCODE

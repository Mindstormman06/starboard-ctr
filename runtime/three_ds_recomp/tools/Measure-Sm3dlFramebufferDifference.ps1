[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$ReferencePath,
    [Parameter(Mandatory)]
    [string]$CandidatePath,
    [ValidateRange(0, 255)]
    [int]$ChangedPixelThreshold = 2,
    [ValidateRange(1024, 10000000)]
    [int]$MaximumSampledPixels = 240000
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$module = Join-Path $PSScriptRoot "Sm3dlFramebufferArtifact.psm1"
Import-Module $module -Force
$reference = Read-Sm3dlFramebufferBmp -Path $ReferencePath
$candidate = Read-Sm3dlFramebufferBmp -Path $CandidatePath
Compare-Sm3dlFramebufferBmp `
    -Reference $reference `
    -Candidate $candidate `
    -ChangedPixelThreshold $ChangedPixelThreshold `
    -MaximumSampledPixels $MaximumSampledPixels

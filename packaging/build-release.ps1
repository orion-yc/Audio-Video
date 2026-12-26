param(
    [string]$Version,
    [string]$QtRoot,
    [string]$VsDevCmd,
    [string]$FFmpegRoot
)

$ErrorActionPreference = 'Stop'

# Audio-Video uses one ABI: MSVC 2022 x64. Keep the former generic entry
# point so existing build instructions also produce the MSVC release.
$builder = Join-Path $PSScriptRoot 'build-release-msvc.ps1'
& $builder @PSBoundParameters
exit $LASTEXITCODE

param(
    [Parameter(Mandatory)][string]$ProjectFile,
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$QtRoot,
    [Parameter(Mandatory)][string]$VsDevCmd,
    [string]$Version,
    [switch]$UseClientCore
)

$ErrorActionPreference = 'Stop'
$qmake = Join-Path $QtRoot 'bin\qmake.exe'
foreach ($path in @($qmake, $VsDevCmd, $ProjectFile)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing build prerequisite: $path"
    }
}

$options = '"CONFIG+=release"'
if ($UseClientCore) { $options += ' "CONFIG+=use_client_core"' }
if ($Version) {
    $Version = & (Join-Path $PSScriptRoot 'get-version.ps1') -Version $Version
    $options += ' "APP_VERSION={0}"' -f $Version
}
$make = 'nmake /NOLOGO'
$jom = Get-Command jom.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($jom) {
    # Give jom one compile rule per source, not nmake's batch rules.
    $options += ' "CONFIG+=no_batch"'
    $make = '"{0}" -j {1}' -f $jom.Source, [Environment]::ProcessorCount
}
Write-Host "Building $ProjectFile with $make"
$command = 'call "{0}" -arch=x64 -host_arch=x64 && "{1}" "{2}" -spec win32-msvc {3} && {4} /f Makefile.Release' -f `
    $VsDevCmd, $qmake, $ProjectFile, $options, $make
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
Push-Location -LiteralPath $BuildDir
try {
    & cmd.exe /d /c $command
    if ($LASTEXITCODE -ne 0) { throw "MSVC build failed for $ProjectFile (exit $LASTEXITCODE)." }
}
finally {
    Pop-Location
}

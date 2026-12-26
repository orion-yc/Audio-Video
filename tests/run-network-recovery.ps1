param(
    [string]$QtRoot = 'E:\App\Qt\6.11.1\msvc2022_64',
    [string]$VsDevCmd = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat',
    [switch]$UseClientCore
)

$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build = Join-Path $project 'build-msvc-tests'
& (Join-Path $project 'packaging\build-qmake-msvc.ps1') -ProjectFile (Join-Path $PSScriptRoot 'network_recovery.pro') `
    -UseClientCore:$UseClientCore -BuildDir $build -QtRoot $QtRoot -VsDevCmd $VsDevCmd
$testExecutable = Join-Path $build 'release\network_recovery.exe'

$runtimePaths = @(
    (Join-Path $QtRoot 'bin'),
    (Join-Path $project 'third_party\livekit-1.13.0\livekit-sdk-windows-x64-1.13.0\bin'),
    (Join-Path $project 'third_party\vcpkg\installed\x64-windows\bin'),
    (Join-Path $project 'third_party\ffmpeg-master-latest-win64-lgpl-shared\bin')
)
$env:PATH = ($runtimePaths -join ';') + ';' + $env:PATH
$env:QT_QPA_PLATFORM = 'offscreen'

$process = Start-Process -FilePath $testExecutable -WorkingDirectory (Split-Path $testExecutable) `
    -WindowStyle Hidden -PassThru
if (-not $process.WaitForExit(30000)) {
    $process.Kill()
    throw 'Network recovery test exceeded 30 seconds.'
}

$results = Join-Path (Split-Path $testExecutable) 'results.txt'
Get-Content -LiteralPath $results
if ($process.ExitCode -ne 0) {
    throw "Network recovery test failed: $($process.ExitCode)"
}

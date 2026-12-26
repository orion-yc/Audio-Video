param([Parameter(Mandatory)][string]$Version)

$ErrorActionPreference = 'Stop'
$Version = & (Join-Path $PSScriptRoot '..\packaging\get-version.ps1') -Version $Version
$dist = Join-Path $PSScriptRoot '..\dist\MSVC'
$setup = Join-Path $dist "Audio-Video-MSVC-Setup-$Version.exe"
$zip = Join-Path $dist "Audio-Video-MSVC-Portable-$Version.zip"
$checksums = Get-Content -LiteralPath (Join-Path $dist "Audio-Video-MSVC-SHA256-$Version.txt")
if ($checksums.Count -ne 2) { throw 'Expected two SHA-256 checksums.' }
foreach ($file in @($setup, $zip)) {
    $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($checksums -cnotcontains "$hash  $([IO.Path]::GetFileName($file))") {
        throw "Checksum mismatch for $file"
    }
}

function Assert-FileVersion([string]$Path) {
    $info = (Get-Item -LiteralPath $Path).VersionInfo
    $actual = $info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart, $info.FilePrivatePart -join '.'
    if ($actual -ne "$Version.0") { throw "Unexpected file version $actual in $Path" }
}

function Test-Client([string]$Directory) {
    $exe = Join-Path $Directory 'Audio-Video.exe'
    Assert-FileVersion $exe
    $start = [Diagnostics.ProcessStartInfo]::new($exe, '--version')
    $start.WorkingDirectory = $Directory
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    # The installed Qt SDK must not mask missing DLLs or platform plugins.
    $start.Environment['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
    foreach ($key in 'QT_PLUGIN_PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH', 'QT_QPA_PLATFORM') {
        [void]$start.Environment.Remove($key)
    }
    $process = [Diagnostics.Process]::Start($start)
    try {
        if (-not $process.WaitForExit(30000)) {
            $process.Kill()
            throw "Client startup timed out: $exe"
        }
        $reported = $process.StandardOutput.ReadToEnd().Trim()
        if ($process.ExitCode -ne 0 -or $reported -ne $Version) {
            throw "Client startup failed: $exe (exit $($process.ExitCode), version '$reported')"
        }
    } finally {
        $process.Dispose()
    }
    Write-Host "Verified startup and version $Version in $Directory"
}

# Inno Setup registers the application for the current user. Only run this
# install/upgrade test on a disposable GitHub-hosted Windows runner.
if ($env:RUNNER_OS -ne 'Windows' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
    throw 'Installation tests require a GitHub-hosted Windows runner.'
}
$root = Join-Path $env:RUNNER_TEMP ([Guid]::NewGuid().ToString())
$portable = Join-Path $root 'portable'
$installed = Join-Path $root 'installed'
[IO.Compression.ZipFile]::ExtractToDirectory($zip, $portable)
Test-Client $portable
Assert-FileVersion $setup

$config = Join-Path $installed 'config.ini'
$expected = (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot '..\packaging\config.ini')).Hash
if ((Get-FileHash -LiteralPath (Join-Path $portable 'config.ini')).Hash -ne $expected) {
    throw 'The portable archive does not contain the default config.ini.'
}
foreach ($phase in 'install', 'upgrade') {
    $arguments = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /DIR="{0}" /LOG="{1}\{2}.log"' -f $installed, $root, $phase
    $process = Start-Process -FilePath $setup -ArgumentList $arguments -Wait -PassThru
    if ($process.ExitCode -ne 0) {
        Get-Content -LiteralPath "$root\$phase.log" -Tail 30
        throw "Installer failed during $phase (exit $($process.ExitCode))."
    }
    if ((Get-FileHash -LiteralPath $config).Hash -ne $expected) {
        throw "Unexpected config.ini after $phase."
    }
    if ($phase -eq 'install') {
        Set-Content -LiteralPath $config -Encoding ascii -Value '[Net]', 'gateway=https://custom.invalid'
        $expected = (Get-FileHash -LiteralPath $config).Hash
    }
}
Test-Client $installed
Write-Host 'Verified checksums, default settings, and preservation of config.ini on reinstall.'

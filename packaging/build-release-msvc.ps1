param(
    [string]$Version,
    [string]$QtRoot = 'E:\App\Qt\6.11.1\msvc2022_64',
    [string]$VsDevCmd = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat',
    [string]$FFmpegRoot = '',
    [switch]$UseClientCore
)

$ErrorActionPreference = 'Stop'
$Version = & (Join-Path $PSScriptRoot 'get-version.ps1') -Version $Version

$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
if ([string]::IsNullOrWhiteSpace($FFmpegRoot)) {
    $FFmpegRoot = Join-Path $projectRoot 'third_party\ffmpeg-master-latest-win64-lgpl-shared'
}

$livekitRoot = Join-Path $projectRoot 'third_party\livekit-1.13.0\livekit-sdk-windows-x64-1.13.0'
if (-not (Test-Path -LiteralPath (Join-Path $livekitRoot 'lib\livekit.lib'))) {
    & (Join-Path $PSScriptRoot 'install-livekit-sdk.ps1')
}
$buildDir = Join-Path $projectRoot 'build-msvc'
$releaseDir = Join-Path $buildDir 'release'
$distRoot = Join-Path $projectRoot 'dist'
$distDir = Join-Path $distRoot 'MSVC'
$artifactName = 'Audio-Video-MSVC'
$stageDir = Join-Path $distDir "$artifactName-$Version"
$portableZip = Join-Path $distDir "$artifactName-Portable-$Version.zip"
$vcpkgInstalled = Join-Path $projectRoot 'third_party\vcpkg\installed\x64-windows'
$ffmpegBin = Join-Path $FFmpegRoot 'bin'
$ffmpegLicense = Join-Path $FFmpegRoot 'LICENSE.txt'
$cascadeDir = Join-Path $PSScriptRoot 'cascades'
$windeployqt = Join-Path $QtRoot 'bin\windeployqt.exe'
$isccCandidates = @(
    (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
    'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
    'C:\Program Files\Inno Setup 6\ISCC.exe'
)
$iscc = $isccCandidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1

function Assert-Tool([string]$Path, [string]$Name) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Name was not found at $Path"
    }
}

function Assert-WithinProject([string]$Path) {
    $resolved = [IO.Path]::GetFullPath($Path)
    $rootPrefix = $projectRoot.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
    if (-not $resolved.StartsWith($rootPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to modify a path outside the project: $resolved"
    }
}

Assert-Tool $windeployqt 'MSVC windeployqt'
Assert-Tool $ffmpegLicense 'FFmpeg LGPL license'
if (-not $iscc) {
    throw 'Inno Setup 6 was not found. Install JRSoftware.InnoSetup first.'
}

$requiredBuildDependencies = @(
    'include\opencv4\opencv2\core.hpp',
    'lib\opencv_world4.lib',
    'lib\speex.lib',
    'bin\opencv_world4.dll',
    'bin\speex-1.dll'
)
foreach ($relativePath in $requiredBuildDependencies) {
    Assert-Tool (Join-Path $vcpkgInstalled $relativePath) "bundled dependency $relativePath"
}

$sourceExe = Join-Path $releaseDir 'Audio-Video.exe'
$stageExe = Join-Path $stageDir 'Audio-Video.exe'
$blockingPaths = @($sourceExe, $stageExe)
$running = Get-Process -Name 'Meeting02', 'Meeting', 'Audio-Video' -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and ($blockingPaths -contains [IO.Path]::GetFullPath($_.Path)) }
if ($running) {
    throw "Close the running Audio-Video client for version $Version before packaging."
}

& (Join-Path $PSScriptRoot 'build-qmake-msvc.ps1') -ProjectFile (Join-Path $projectRoot 'Meeting02.pro') `
    -UseClientCore:$UseClientCore -BuildDir $buildDir -QtRoot $QtRoot -VsDevCmd $VsDevCmd -Version $Version
New-Item -ItemType Directory -Force -Path $distDir | Out-Null

Assert-WithinProject $stageDir
if (Test-Path -LiteralPath $stageDir) {
    Remove-Item -LiteralPath $stageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $stageDir | Out-Null

Assert-Tool $sourceExe 'Audio-Video executable'
Copy-Item -LiteralPath $sourceExe -Destination (Join-Path $stageDir 'Audio-Video.exe')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config.ini') -Destination $stageDir
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README-MSVC.txt') -Destination (Join-Path $stageDir 'README.txt')

$eyeCascade = Join-Path $cascadeDir 'haarcascade_eye.xml'
$faceCascade = Join-Path $cascadeDir 'haarcascade_frontalface_default.xml'
Assert-Tool $eyeCascade 'OpenCV eye cascade'
Assert-Tool $faceCascade 'OpenCV face cascade'
Copy-Item -LiteralPath $eyeCascade, $faceCascade -Destination $stageDir

$vcpkgRuntimeDir = Join-Path $vcpkgInstalled 'bin'
$vcpkgRuntimeDlls = Get-ChildItem -LiteralPath $vcpkgRuntimeDir -Filter '*.dll' -File
if ($vcpkgRuntimeDlls.Count -eq 0) { throw 'vcpkg runtime DLLs were not found.' }
$vcpkgRuntimeDlls | Copy-Item -Destination $stageDir
foreach ($name in @('livekit.dll', 'livekit_ffi.dll')) {
    $dll = Join-Path $livekitRoot "bin\$name"
    Assert-Tool $dll "LiveKit runtime $name"
    Copy-Item -LiteralPath $dll -Destination $stageDir
}

$deployCommand = 'call "{0}" -arch=x64 -host_arch=x64 && "{1}" --release --compiler-runtime --no-translations "{2}"' -f `
    $VsDevCmd, $windeployqt, (Join-Path $stageDir 'Audio-Video.exe')
& cmd.exe /d /c $deployCommand
if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed.' }

$vsInstallRoot = Split-Path (Split-Path (Split-Path $VsDevCmd -Parent) -Parent) -Parent
$vcRedistRoot = Join-Path $vsInstallRoot 'VC\Redist\MSVC'
$vcRuntimeDirectory = Get-ChildItem -LiteralPath $vcRedistRoot -Directory -ErrorAction SilentlyContinue |
    Sort-Object Name -Descending |
    ForEach-Object {
        Get-ChildItem -LiteralPath (Join-Path $_.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' `
            -ErrorAction SilentlyContinue
    } |
    Select-Object -First 1
if (-not $vcRuntimeDirectory) {
    throw 'MSVC x64 runtime directory was not found.'
}
$vcRuntimeDlls = Get-ChildItem -LiteralPath $vcRuntimeDirectory.FullName -Filter '*.dll' -File
if ($vcRuntimeDlls.Count -eq 0) {
    throw 'MSVC x64 runtime DLLs were not found.'
}
$vcRuntimeDlls | Copy-Item -Destination $stageDir

if (-not (Test-Path -LiteralPath $ffmpegBin -PathType Container)) {
    throw "FFmpeg runtime directory was not found at $ffmpegBin"
}
$ffmpegRuntimeFiles = @('avcodec-63.dll', 'avutil-61.dll', 'swresample-7.dll', 'swscale-10.dll')
foreach ($fileName in $ffmpegRuntimeFiles) {
    Assert-Tool (Join-Path $ffmpegBin $fileName) "FFmpeg runtime $fileName"
    Copy-Item -LiteralPath (Join-Path $ffmpegBin $fileName) -Destination $stageDir
}
$licenseDir = Join-Path $stageDir 'THIRD_PARTY_LICENSES'
New-Item -ItemType Directory -Force -Path $licenseDir | Out-Null
Copy-Item -LiteralPath $ffmpegLicense -Destination (Join-Path $licenseDir 'FFmpeg-LGPL-3.0.txt')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'licenses\LiveKit-Apache-2.0.txt') -Destination (Join-Path $licenseDir 'LiveKit-Apache-2.0.txt')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'licenses\OpenCV-4.12.0.txt') -Destination (Join-Path $licenseDir 'OpenCV-4.12.0.txt')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'THIRD_PARTY_NOTICES.txt') -Destination $stageDir

$requiredFiles = @(
    'Audio-Video.exe', 'config.ini', 'README.txt', 'livekit.dll', 'livekit_ffi.dll', 'Qt6WebSockets.dll', 'Qt6Core.dll', 'Qt6Gui.dll',
    'Qt6Widgets.dll', 'Qt6Network.dll', 'Qt6Multimedia.dll', 'msvcp140.dll', 'speex-1.dll', 'jpeg62.dll', 'opencv_world4.dll',
    'libpng16.dll', 'libwebp.dll', 'libwebpdecoder.dll', 'libwebpdemux.dll', 'libwebpmux.dll', 'liblzma.dll',
    'tiff.dll', 'turbojpeg.dll', 'z.dll', 'avcodec-63.dll',
    'vcruntime140.dll', 'vcruntime140_1.dll',
    'avutil-61.dll', 'swresample-7.dll', 'swscale-10.dll', 'THIRD_PARTY_NOTICES.txt',
    'THIRD_PARTY_LICENSES\FFmpeg-LGPL-3.0.txt', 'THIRD_PARTY_LICENSES\OpenCV-4.12.0.txt', 'haarcascade_eye.xml',
    'haarcascade_frontalface_default.xml', 'platforms\qwindows.dll', 'THIRD_PARTY_LICENSES\LiveKit-Apache-2.0.txt'
)
foreach ($relativePath in $requiredFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $stageDir $relativePath) -PathType Leaf)) {
        throw "Required deployment file is missing: $relativePath"
    }
}

Assert-WithinProject $portableZip
if (Test-Path -LiteralPath $portableZip) { Remove-Item -LiteralPath $portableZip -Force }
Compress-Archive -Path (Join-Path $stageDir '*') -DestinationPath $portableZip -CompressionLevel Optimal

& $iscc "/DAppVersion=$Version" '/DAppVariant=-MSVC' '/DAppDistribution=MSVC' `
    (Join-Path $PSScriptRoot 'Meeting.iss')
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup compilation failed.' }

$installer = Join-Path $distDir "$artifactName-Setup-$Version.exe"
Assert-Tool $installer 'Audio-Video MSVC installer'
$checksums = Join-Path $distDir "$artifactName-SHA256-$Version.txt"
$hashes = foreach ($file in @($installer, $portableZip)) {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash.ToLowerInvariant()
    "$hash  $([IO.Path]::GetFileName($file))"
}
Set-Content -LiteralPath $checksums -Value $hashes -Encoding ascii
Get-Item -LiteralPath $installer, $portableZip, $checksums | Select-Object FullName, Length, LastWriteTime

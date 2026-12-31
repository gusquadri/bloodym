$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = Split-Path -Parent $PSScriptRoot
$version = 'n8.1'
$archiveName = 'ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip'
$url = "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/$archiveName"
$expectedSha256 = '1BD4466BB6675B2E277F7F767FE7A02927F3D543E30728CA0F32FF34E7CCC95E'
$prefix = Join-Path $root 'out\ffmpeg'
$pkgMirror = Join-Path $root 'packages\audio\third_party\ffmpeg'
$stamp = Join-Path $prefix ".built-$version"

if ((Test-Path $stamp) -and (Test-Path (Join-Path $pkgMirror 'include\libavformat\avformat.h'))) {
    exit 0
}

$work = Join-Path ([System.IO.Path]::GetTempPath()) ("bloodym-ffmpeg-" + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work -Force | Out-Null
try {
    $zipPath = Join-Path $work $archiveName
    if ($env:BLOODYM_FFMPEG_ZIP -and (Test-Path $env:BLOODYM_FFMPEG_ZIP)) {
        Copy-Item -LiteralPath $env:BLOODYM_FFMPEG_ZIP -Destination $zipPath
    } else {
        Invoke-WebRequest -Uri $url -OutFile $zipPath -UseBasicParsing
    }
    $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $zipPath).Hash
    if ($actual -ne $expectedSha256) {
        throw "FFmpeg SHA-256 mismatch: expected $expectedSha256, got $actual"
    }
    $extract = Join-Path $work 'extract'
    Expand-Archive -LiteralPath $zipPath -DestinationPath $extract -Force
    $inner = Get-ChildItem -LiteralPath $extract -Directory | Select-Object -First 1
    if (-not $inner) {
        throw 'FFmpeg archive contained no top-level directory'
    }

    foreach ($dir in @($prefix, $pkgMirror)) {
        if (Test-Path $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    foreach ($sub in @('include', 'lib')) {
        Copy-Item -LiteralPath (Join-Path $inner.FullName $sub) -Destination $prefix -Recurse
        Copy-Item -LiteralPath (Join-Path $inner.FullName $sub) -Destination $pkgMirror -Recurse
    }
    $binDst = Join-Path $prefix 'bin'
    New-Item -ItemType Directory -Path $binDst -Force | Out-Null
    foreach ($dll in @('avcodec-62.dll', 'avformat-62.dll', 'avutil-60.dll', 'swresample-6.dll')) {
        Copy-Item -LiteralPath (Join-Path $inner.FullName "bin\$dll") -Destination $binDst
    }
    Copy-Item -LiteralPath (Join-Path $inner.FullName 'LICENSE.txt') -Destination (Join-Path $prefix 'FFmpeg-LGPL.txt')
    Copy-Item -LiteralPath (Join-Path $inner.FullName 'LICENSE.txt') -Destination (Join-Path $pkgMirror 'LICENSE.txt')
    Set-Content -LiteralPath $stamp -Value $expectedSha256 -NoNewline
    Write-Output "out/ffmpeg + packages/audio/third_party/ffmpeg (FFmpeg $version, LGPL 3.0)"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

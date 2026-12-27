param(
    # mingw-w64 bin 目录（含 g++.exe / windres.exe）。留空则用 PATH 中的 g++。
    [string]$Toolchain = ''
)
$ErrorActionPreference = 'Stop'
$cpp = $PSScriptRoot

if ($Toolchain) {
    $bin = $Toolchain
    $gxx = Join-Path $bin 'g++.exe'
    $windres = Join-Path $bin 'windres.exe'
} else {
    $gxx = (Get-Command g++.exe -ErrorAction SilentlyContinue).Source
    $windres = (Get-Command windres.exe -ErrorAction SilentlyContinue).Source
    if (-not $gxx -or -not $windres) { throw '未找到 g++ / windres，请把 mingw-w64 加入 PATH 或用 -Toolchain 指定 bin 目录' }
}

Push-Location $cpp
try {
    & $windres -O coff -i app.rc -o app_res.o
    if ($LASTEXITCODE -ne 0) { throw "windres failed ($LASTEXITCODE)" }
    & $gxx -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -finput-charset=UTF-8 -static -s dgh.cpp app_res.o -o DeltaGameHelper.exe -lcomctl32 -lole32 -luuid -lgdiplus -lgdi32 -luser32 -lshell32 -ladvapi32 -lshlwapi
    if ($LASTEXITCODE -ne 0) { throw "g++ failed ($LASTEXITCODE)" }
    $f = Get-Item "$cpp\DeltaGameHelper.exe"
    Write-Host "build ok: $($f.Length) bytes"
} finally {
    Pop-Location
}

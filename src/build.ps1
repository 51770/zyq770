$ErrorActionPreference = 'Stop'
$bin = 'C:\Users\770\Downloads\BatteryHub\toolchain\mingw64\bin'
$proj = Split-Path -Parent $PSScriptRoot
$cpp = $PSScriptRoot
Push-Location $cpp
try {
    & "$bin\windres.exe" -O coff -i app.rc -o app_res.o
    if ($LASTEXITCODE -ne 0) { throw "windres failed ($LASTEXITCODE)" }
    & "$bin\g++.exe" -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -finput-charset=UTF-8 `
        -I "$proj\third_party\vosk" -static -s dh.cpp app_res.o `
        "$proj\third_party\vosk\libvosk.dll" -o DeltaGameVoiceAssistant.exe `
        -lcomctl32 -lwinmm -lshlwapi -lshell32 -lgdi32 -luser32 -ladvapi32 -lole32 -luuid -lgdiplus -luxtheme
    if ($LASTEXITCODE -ne 0) { throw "g++ failed ($LASTEXITCODE)" }
    $f = Get-Item "$cpp\DeltaGameVoiceAssistant.exe"
    Write-Host "build ok: $($f.Length) bytes"
} finally {
    Pop-Location
}

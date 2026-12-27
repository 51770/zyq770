@echo off
rem Restore resolution (same as DeltaGameHelper.exe --restore)
cd /d "%~dp0"
start "" "DeltaGameHelper.exe" --restore
exit /b

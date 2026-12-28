@echo off
rem Restore resolution (same as DeltaGameVoiceAssistant.exe --restore)
cd /d "%~dp0"
start "" "DeltaGameVoiceAssistant.exe" --restore
exit /b
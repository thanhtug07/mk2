@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0setup-cli.ps1" %*
set "setup_exit=%errorlevel%"
endlocal & exit /b %setup_exit%

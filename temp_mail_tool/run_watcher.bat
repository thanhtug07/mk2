@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"
where py >nul 2>nul
if not errorlevel 1 (
  py -3 tools\temp_mail_watcher.py %*
  exit /b !errorlevel!
)
where python >nul 2>nul
if not errorlevel 1 (
  python tools\temp_mail_watcher.py %*
  exit /b !errorlevel!
)
echo Python 3.10+ was not found. Install Python and rerun.
exit /b 1

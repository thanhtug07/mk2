$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$InstallDir = Join-Path $env:LOCALAPPDATA "Programs\TempMailTool"

try {
    $python = Get-Command py -ErrorAction SilentlyContinue
    if ($python) {
        & py -3 -c "import sys; raise SystemExit(0 if sys.version_info >= (3, 10) else 1)"
        if ($LASTEXITCODE -ne 0) { throw "Python 3.10+ is required. Install Python and reopen this terminal." }
    } else {
        $python = Get-Command python -ErrorAction SilentlyContinue
        if (-not $python) { throw "Python 3.10+ was not found. Install Python, then rerun this script." }
        & python -c "import sys; raise SystemExit(0 if sys.version_info >= (3, 10) else 1)"
        if ($LASTEXITCODE -ne 0) { throw "Python 3.10+ is required. Install a newer Python and reopen this terminal." }
    }

    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "tools\temp_mail_cli.py") -Destination $InstallDir -Force
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "tools\temp_mail_watcher.py") -Destination $InstallDir -Force
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "tools\address_list_audit.py") -Destination $InstallDir -Force
    $launcher = Join-Path $InstallDir "temp-mail-watcher.cmd"
    @'
@echo off
setlocal EnableDelayedExpansion
where py >nul 2>nul
if not errorlevel 1 (
  py -3 "%~dp0temp_mail_watcher.py" %*
  exit /b !errorlevel!
)
python "%~dp0temp_mail_watcher.py" %*
exit /b !errorlevel!
'@ | Set-Content -LiteralPath $launcher -Encoding ASCII

    $auditLauncher = Join-Path $InstallDir "temp-mail-audit.cmd"
    @'
@echo off
setlocal EnableDelayedExpansion
where py >nul 2>nul
if not errorlevel 1 (
  py -3 "%~dp0address_list_audit.py" %*
  exit /b !errorlevel!
)
python "%~dp0address_list_audit.py" %*
exit /b !errorlevel!
'@ | Set-Content -LiteralPath $auditLauncher -Encoding ASCII

    Write-Host "Installed CLI tools to $InstallDir" -ForegroundColor Green
    Write-Host "Watcher: `"$launcher`" --provider 1secmail --new --copy-code"
    Write-Host "Offline audit: `"$auditLauncher`" path-to-file.txt --report audit.csv"
    exit 0
}
catch {
    Write-Error $_
    exit 1
}

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $ProjectRoot "build"
$ExeRelativePath = Join-Path "Release" "TempMailTool.exe"
$BuiltExe = Join-Path $BuildDir $ExeRelativePath

function Require-Command([string] $Name, [string] $InstallHint) {
    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) {
        throw "$Name was not found. $InstallHint"
    }
}

try {
    Require-Command "git" "Install Git for Windows, then reopen this terminal."
    Require-Command "cmake" "Install CMake 3.20+ (for example: winget install --id Kitware.CMake)."

    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "Visual Studio 2022 with the Desktop development with C++ workload is required."
    }
    $vsInstall = & $vswhere -latest -products '*' -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsInstall) {
        throw "Visual Studio 2022 C++ tools were not found. In Visual Studio Installer add 'Desktop development with C++' and the x64/x86 MSVC tools."
    }

    Write-Host "[TempMailTool] Configure x64 Release build..." -ForegroundColor Cyan
    & cmake -S $ProjectRoot -B $BuildDir -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed with exit code $LASTEXITCODE." }

    Write-Host "[TempMailTool] Build GUI and tests..." -ForegroundColor Cyan
    & cmake --build $BuildDir --config Release --parallel --target TempMailTool code_extractor_test
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE." }

    Write-Host "[TempMailTool] Run available tests..." -ForegroundColor Cyan
    & ctest --test-dir $BuildDir -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "One or more tests failed with exit code $LASTEXITCODE." }
    if (-not (Test-Path $BuiltExe)) { throw "Build completed but expected executable was not found: $BuiltExe" }

    $InstallDir = Join-Path $env:LOCALAPPDATA "Programs\TempMailTool"
    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
    Copy-Item -LiteralPath $BuiltExe -Destination (Join-Path $InstallDir "TempMailTool.exe") -Force
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "tools\temp_mail_cli.py") -Destination $InstallDir -Force
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "tools\temp_mail_watcher.py") -Destination $InstallDir -Force
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "tools\address_list_audit.py") -Destination $InstallDir -Force

    $cliLauncher = Join-Path $InstallDir "temp-mail-watcher.cmd"
    @'
@echo off
setlocal EnableDelayedExpansion
where py >nul 2>nul
if not errorlevel 1 (
  py -3 "%~dp0temp_mail_watcher.py" %*
  exit /b !errorlevel!
)
where python >nul 2>nul
if not errorlevel 1 (
  python "%~dp0temp_mail_watcher.py" %*
  exit /b !errorlevel!
)
echo Python 3.10+ is required for the CLI watcher. Install it from python.org or Microsoft Store.
exit /b 1
'@ | Set-Content -LiteralPath $cliLauncher -Encoding ASCII

    $auditLauncher = Join-Path $InstallDir "temp-mail-audit.cmd"
    @'
@echo off
setlocal EnableDelayedExpansion
where py >nul 2>nul
if not errorlevel 1 (
  py -3 "%~dp0address_list_audit.py" %*
  exit /b !errorlevel!
)
where python >nul 2>nul
if not errorlevel 1 (
  python "%~dp0address_list_audit.py" %*
  exit /b !errorlevel!
)
echo Python 3.10+ is required for offline address-format audit.
exit /b 1
'@ | Set-Content -LiteralPath $auditLauncher -Encoding ASCII

    $startMenu = [Environment]::GetFolderPath([Environment+SpecialFolder]::StartMenu)
    $programsDir = Join-Path $startMenu "Programs"
    New-Item -ItemType Directory -Path $programsDir -Force | Out-Null
    $shell = New-Object -ComObject WScript.Shell
    $shortcutPath = Join-Path $programsDir "Temp Mail Tool.lnk"
    $shortcut = $shell.CreateShortcut($shortcutPath)
    $shortcut.TargetPath = Join-Path $InstallDir "TempMailTool.exe"
    $shortcut.WorkingDirectory = $InstallDir
    $shortcut.IconLocation = (Join-Path $InstallDir "TempMailTool.exe") + ",0"
    $shortcut.Save()

    Write-Host ""
    Write-Host "Installed successfully:" -ForegroundColor Green
    Write-Host "  GUI: $InstallDir\TempMailTool.exe"
    Write-Host "  Start Menu: Temp Mail Tool"
    Write-Host "  CLI watcher: `"$cliLauncher`" --provider 1secmail --new --copy-code"
    Write-Host "  Offline audit: `"$auditLauncher`" path-to-file.txt --report audit.csv"
    exit 0
}
catch {
    Write-Error $_
    exit 1
}

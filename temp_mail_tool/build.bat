@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo [TempMailTool] Checking Windows build requirements...
where cmake >nul 2>nul
if errorlevel 1 (
  echo [ERROR] CMake 3.20+ was not found. Install it and reopen the terminal.
  echo         Example: winget install --id Kitware.CMake
  exit /b 1
)
where git >nul 2>nul
if errorlevel 1 (
  echo [ERROR] Git for Windows was not found. Install Git and reopen the terminal.
  exit /b 1
)
if not exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
  echo [ERROR] Visual Studio 2022 Installer was not found.
  echo         Install VS 2022 with the Desktop development with C++ workload.
  exit /b 1
)

echo [TempMailTool] Configuring x64 Release (CMake downloads pinned dependencies)...
cmake -S "%~dp0." -B "%~dp0build" -G "Visual Studio 17 2022" -A x64
if errorlevel 1 (
  echo [ERROR] CMake configure/dependency download failed.
  exit /b 1
)

echo [TempMailTool] Building GUI and C++ test target...
cmake --build "%~dp0build" --config Release --parallel --target TempMailTool code_extractor_test
if errorlevel 1 (
  echo [ERROR] Build failed. See the compiler output above.
  exit /b 1
)

echo [TempMailTool] Running available tests...
ctest --test-dir "%~dp0build" -C Release --output-on-failure
if errorlevel 1 (
  echo [ERROR] One or more tests failed.
  exit /b 1
)

if not exist "%~dp0build\Release\TempMailTool.exe" (
  echo [ERROR] Build returned success but TempMailTool.exe was not found.
  exit /b 1
)
if not exist "%~dp0dist" mkdir "%~dp0dist"
copy /y "%~dp0build\Release\TempMailTool.exe" "%~dp0dist\TempMailTool.exe" >nul
if errorlevel 1 (
  echo [ERROR] Could not copy the executable to dist\.
  exit /b 1
)

echo.
echo [OK] Build and tests completed.
echo GUI:     %~dp0dist\TempMailTool.exe
echo CMake:   %~dp0build\
echo Install: run setup.bat to copy the app and create a Start Menu shortcut.
endlocal
exit /b 0

@echo off
setlocal
cd /d "%~dp0"
echo [TempMailTool] Configuring (CMake + MSVC x64)...
cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
  echo [ERROR] CMake configure failed. Install Visual Studio 2022 with Desktop C++ and CMake.
  exit /b 1
)
echo [TempMailTool] Building Release...
cmake --build build --config Release
if errorlevel 1 (
  echo [ERROR] Build failed.
  exit /b 1
)
echo.
echo [OK] Built: build\Release\TempMailTool.exe
echo Run it with: build\Release\TempMailTool.exe
endlocal

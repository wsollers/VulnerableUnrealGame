@echo off
setlocal enabledelayedexpansion

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo Error: vswhere.exe not found. Please install Visual Studio with C++ tools.
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    set "VS_PATH=%%i"
)

if "%VS_PATH%"=="" (
    echo Error: MSVC C++ build tools not found.
    exit /b 1
)

call "%VS_PATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo Error: Failed to initialize MSVC x64 environment.
    exit /b 1
)

set "CMAKE_EXE=%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "NINJA_EXE=%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

if not exist "%CMAKE_EXE%" (
    set "CMAKE_EXE=cmake"
)

set "CONFIG=Release"
if not "%~1"=="" set "CONFIG=%~1"

if exist "Tools\GenerateAssets.py" (
    where python >nul 2>nul
    if not errorlevel 1 (
        python Tools\GenerateAssets.py
    )
)

if exist "%NINJA_EXE%" (
    "%CMAKE_EXE%" -S . -B build -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA_EXE%" -DCMAKE_BUILD_TYPE=%CONFIG%
    if errorlevel 1 exit /b 1
    "%CMAKE_EXE%" --build build --config %CONFIG%
    if errorlevel 1 exit /b 1
) else (
    "%CMAKE_EXE%" -S . -B build -DCMAKE_BUILD_TYPE=%CONFIG%
    if errorlevel 1 exit /b 1
    "%CMAKE_EXE%" --build build --config %CONFIG%
    if errorlevel 1 exit /b 1
)

echo.
echo Build succeeded:
echo   Game Client : build\bin\BattleshipStandalone.exe
echo   Test Suite  : build\bin\BattleshipTests.exe
exit /b 0

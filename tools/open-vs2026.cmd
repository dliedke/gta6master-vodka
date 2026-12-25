@echo off
rem Generates the Visual Studio 2026 solution in build\vs2026 and opens it.
rem Extra arguments go to CMake: "open-vs2026.cmd -DBUILD_TESTING=ON" adds the test projects.
setlocal
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
set "VSDIR="
for /f "usebackq delims=" %%i in (`vswhere -latest -prerelease -version "[18.0,19.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR echo Visual Studio 2026 with the C++ desktop workload was not found.& pause & exit /b 1
set "CMAKE=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE%" set "CMAKE=cmake"
for %%i in ("%~dp0..") do set "ROOT=%%~fi"
"%CMAKE%" -S "%ROOT%" -B "%ROOT%\build\vs2026" -G "Visual Studio 18 2026" -A x64 -DBUILD_TESTING=OFF %*
if errorlevel 1 echo CMake could not generate the solution.& pause & exit /b 1
start "" "%VSDIR%\Common7\IDE\devenv.exe" "%ROOT%\build\vs2026\gta6master.slnx"

@echo off
rem Build SpringQuickLook.Qt with MSVC (VS BuildTools) + Ninja + Qt 6.12.
setlocal
set "ROOT=%~dp0.."
set "BUILD=%ROOT%\build"
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set "NINJA=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
set "QT=D:\Qt\6.12.0\msvc2022_64"

call "%VCVARS%" || exit /b 1
set "BUILD_ARGS="
if /i "%~1"=="clean" set "BUILD_ARGS=--clean-first"
cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" -DCMAKE_PREFIX_PATH="%QT%" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%BUILD%" %BUILD_ARGS% || exit /b 1
endlocal
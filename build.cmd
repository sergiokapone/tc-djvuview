@echo off
rem Builds DjVuView.wlx (x86) and DjVuView.wlx64 with the portable MSVC.
rem Usage: build.cmd [rebuild]
setlocal
rem MSVC = a folder with vcvars32 and vcvars64 (.bat or .cmd), for Visual Studio
rem ...\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build
if not defined MSVC set "MSVC=D:\Programs\Programming\MSVC"
set "TARGET=all"
if /i "%~1"=="rebuild" set "TARGET=rebuild"
cmd /c ""%~f0.arch.cmd" "%MSVC%\vcvars32" x86 %TARGET%" || exit /b 1
cmd /c ""%~f0.arch.cmd" "%MSVC%\vcvars64" x64 %TARGET%" || exit /b 1
echo OK

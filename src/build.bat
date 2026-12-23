@echo off
rem Builds winmm.dll (32-bit) with the Zig toolchain (tested with Zig 0.13.0).
rem Usage: build.bat [path\to\zig.exe] [output folder]
rem   output folder defaults to the game folder two levels up (..\..),
rem   i.e. this repo checked out as "<game folder>\Comanche Fix".
setlocal
set ZIG=%~1
if "%ZIG%"=="" set ZIG=zig
set OUT=%~2
if "%OUT%"=="" set OUT=..\..
cd /d "%~dp0"
"%ZIG%" cc -target x86-windows-gnu -O2 -shared -o "%OUT%\winmm.dll" winmm_proxy.c forward.c aimfix.c -luser32 -lkernel32
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
del /q "%OUT%\winmm.lib" "%OUT%\winmm.pdb" 2>nul
echo Built %OUT%\winmm.dll

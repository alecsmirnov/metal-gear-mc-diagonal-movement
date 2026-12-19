@echo off
rem Build metal-gear-mc-diagonal-movement.asi with w64devkit (or any MinGW-w64 GCC with C++23 support on PATH).
rem Usage:  build.bat [path-to-w64devkit-bin]
setlocal
if not "%~1"=="" set "PATH=%~1;%PATH%"
cd /d "%~dp0"

gcc -O2 -I. -c Zydis.c -o Zydis.o || exit /b 1
g++ -O2 -std=c++23 -I. -c safetyhook.cpp -o safetyhook.o || exit /b 1
g++ -O2 -std=c++23 -I. -c metal_gear_mc_diagonal_movement.cpp -o metal_gear_mc_diagonal_movement.o || exit /b 1
if not exist "..\dist" mkdir "..\dist"
g++ -shared -o "..\dist\metal-gear-mc-diagonal-movement.asi" metal_gear_mc_diagonal_movement.o safetyhook.o Zydis.o -static -static-libgcc -static-libstdc++ -Wl,-s || exit /b 1
copy /Y "..\config\metal-gear-mc-diagonal-movement.ini" "..\dist\metal-gear-mc-diagonal-movement.ini" >nul || exit /b 1
echo Built ..\dist\metal-gear-mc-diagonal-movement.asi (default INI copied to ..\dist\)
endlocal

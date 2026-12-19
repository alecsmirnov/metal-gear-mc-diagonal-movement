@echo off
rem Runs the host unit tests and the static smoke check.
rem Usage:  run_tests.bat [path-to-w64devkit-bin] [game_dir]
setlocal
if not "%~1"=="" set "PATH=%~1;%PATH%"
cd /d "%~dp0"

g++ -O2 -std=c++23 -Wall -Wextra -I..\src test_core.cpp -o test_core.exe || exit /b 1
test_core.exe || exit /b 1
if "%~2"=="" (
    python smoke_check.py || exit /b 1
) else (
    python smoke_check.py "%~2" || exit /b 1
)
echo All tests passed.
endlocal

@echo off
setlocal

set "SCRIPT_DIR=%~dp0"
set "SRC=%SCRIPT_DIR%win_main.cpp"
set "OUT=%SCRIPT_DIR%lock_music_pause.exe"

where cl >nul 2>nul
if %errorlevel%==0 (
    echo [MSVC] Compiling %OUT% ...
    cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 "%SRC%" /Fe:"%OUT%" wtsapi32.lib ole32.lib advapi32.lib user32.lib
    if errorlevel 1 exit /b 1
    echo Build succeeded: %OUT%
    exit /b 0
)

where g++ >nul 2>nul
if %errorlevel%==0 (
    echo [MinGW] Compiling %OUT% ...
    g++ -std=c++17 -O2 -Wall -Wextra -municode "%SRC%" -o "%OUT%" -lwtsapi32 -lole32 -luuid -ladvapi32 -luser32
    if errorlevel 1 exit /b 1
    echo Build succeeded: %OUT%
    exit /b 0
)

echo Error: Neither MSVC (cl.exe) nor MinGW-w64 (g++.exe) was found in PATH.
echo Please run this script inside "Developer Command Prompt for VS" or install MinGW-w64.
exit /b 1

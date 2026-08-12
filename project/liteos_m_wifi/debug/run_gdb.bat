@echo off
setlocal
REM =====================================================================
REM  One-shot: start J-Link GDB server, then attach arm-none-eabi-gdb
REM  with the Debug symbols + breakpoints. Run from anywhere (it cds to
REM  the repo root). The server exits when GDB disconnects (-singlerun).
REM
REM  PREREQUISITE: flash build-liteos-wifi-dbg\bin\flashimage.bin first.
REM =====================================================================
cd /d "%~dp0..\..\.."

set JLINK=D:\Program\SEGGER\JLink_V642c\JLinkGDBServerCL.exe
if defined CROSS_TOOLCHAIN_ROOT (
    set "GDB=%CROSS_TOOLCHAIN_ROOT%\bin\arm-none-eabi-gdb.exe"
) else (
    set "GDB=E:\code\cross_build_tools_win10\gcc-arm-none-eabi-10-2020-q4-major\bin\arm-none-eabi-gdb.exe"
)

echo [*] Starting J-Link GDB server (Cortex-M4 / SWD / 4 MHz)...
start "JLinkGDBServer" /min "%JLINK%" -device Cortex-M4 -if SWD -speed 4000 -port 2331 -nogui -singlerun
timeout /t 2 /nobreak >nul

echo [*] Starting arm-none-eabi-gdb (attach)...
"%GDB%" -x project\liteos_m_wifi\debug\debug.gdb

echo [*] GDB exited.

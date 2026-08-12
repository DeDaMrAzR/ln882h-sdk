@echo off
REM =====================================================================
REM  J-Link GDB Server for LN882H (Cortex-M4F) over SWD.
REM  Run this in its OWN console and LEAVE IT RUNNING while you debug.
REM  (Used by run_gdb.bat automatically, or run manually.)
REM =====================================================================
"D:\Program\SEGGER\JLink_V642c\JLinkGDBServerCL.exe" -device Cortex-M4 -if SWD -speed 4000 -port 2331 -nogui

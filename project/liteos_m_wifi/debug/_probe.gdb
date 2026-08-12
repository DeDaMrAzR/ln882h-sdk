set pagination off
set confirm off
file build-liteos_m_wifi-release/bin/liteos_m_wifi.elf
target remote localhost:2331
monitor reset
monitor halt
printf "\n=== CONNECTED. Core halted at reset. ===\n"
printf "PC      = 0x%08x\n", (unsigned int)$pc
printf "LR      = 0x%08x\n", (unsigned int)$lr
printf "SP      = 0x%08x\n", (unsigned int)$sp
printf "XPSR    = 0x%08x\n", (unsigned int)$xpsr
printf "VTOR    = 0x%08x\n", *(unsigned int*)0xE000ED08
printf "SysTick_Handler sym   = 0x%08x\n", (unsigned int)&SysTick_Handler
printf "vector[SysTick]=VTOR+0x3C = 0x%08x  (should match sym|1)\n", *(unsigned int*)(*(unsigned int*)0xE000ED08 + 0x3C)
printf "OsTickHandler sym     = 0x%08x\n", (unsigned int)&OsTickHandler
detach
quit

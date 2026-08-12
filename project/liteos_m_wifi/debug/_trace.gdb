set pagination off
set confirm off
set breakpoint pending on
file build-liteos_m_wifi-release/bin/liteos_m_wifi.elf
target remote localhost:2331

# Use HARDWARE breakpoints (hbreak) — generic Cortex-M4 device has no flash
# algo in J-Link's DB, so software breakpoints (which patch flash) fail.
# FPB unit on Cortex-M4 has 6 code slots; keep to <=6.

hbreak wifi_rf_image_cal
commands
  silent
  printf "\n>>> HIT wifi_rf_image_cal   (calib reached)\n"
  continue
end

hbreak LOS_Start
commands
  silent
  printf "\n>>> HIT LOS_Start           (past calib+wifi_init -> scheduler!)\n"
  continue
end

hbreak HalExcHardFault
commands
  silent
  printf "\n>>> !!! HIT HalExcHardFault\n"
  printf "CFSR=0x%08x  HFSR=0x%08x\n", *(unsigned int*)0xE000ED28, *(unsigned int*)0xE000ED2C
  printf "BFAR=0x%08x  MMFAR=0x%08x\n", *(unsigned int*)0xE000ED38, *(unsigned int*)0xE000ED34
  printf "handler pc=0x%08x  lr=0x%08x\n", (unsigned int)$pc, (unsigned int)$lr
  bt 12
  quit
end

hbreak HalExcBusFault
commands
  silent
  printf "\n>>> !!! HIT HalExcBusFault\n"
  printf "CFSR=0x%08x  BFAR=0x%08x\n", *(unsigned int*)0xE000ED28, *(unsigned int*)0xE000ED38
  printf "handler pc=0x%08x  lr=0x%08x\n", (unsigned int)$pc, (unsigned int)$lr
  bt 12
  quit
end

hbreak HalExcMemFault
commands
  silent
  printf "\n>>> !!! HIT HalExcMemFault\n"
  printf "CFSR=0x%08x  MMFAR=0x%08x\n", *(unsigned int*)0xE000ED28, *(unsigned int*)0xE000ED34
  printf "handler pc=0x%08x  lr=0x%08x\n", (unsigned int)$pc, (unsigned int)$lr
  bt 12
  quit
end

monitor reset
monitor halt
printf "\n=== reset+halt done, running... (20s budget) ===\n"
continue

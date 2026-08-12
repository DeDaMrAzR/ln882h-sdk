# =====================================================================
#  GDB attach script for LN882H LiteOS-WiFi via J-Link.
#
#  PREREQUISITE: flash build-liteos-wifi-dbg/bin/flashimage.bin to the
#  board FIRST (with your flasher / JFlash), so the Debug image is running.
#  Then start the J-Link GDB server (start_gdbserver.bat) and run gdb
#  with this file:  arm-none-eabi-gdb -x project/liteos_m_wifi/debug/debug.gdb
#  (launched from the repo root; run_gdb.bat does all of this for you)
# =====================================================================

set pagination off
set breakpoint pending on
set print pretty on
set print array on

# --- symbols from the Debug build (the matching image is already flashed) ---
file build-liteos-wifi-dbg/bin/liteos_m_wifi.elf

# --- connect to the J-Link GDB server ---
target remote localhost:2331

# --- reset & halt at the reset vector ---
monitor reset
monitor halt

# =====================================================================
#  Breakpoints for the wifi / LiteOS-M bring-up investigation.
#  (Edit / add to suit. `delete N` to remove one, `clear <fn>` to clear.)
# =====================================================================

# 1. Catch ANY IRQ routed to the LOS default handler.
#    If this hits during the calib -> an interrupt fired with a bad vector
#    (the VTOR/hwiForm override problem). Inspect:  info registers, bt
break HalHwiDefaultHandler

# 2. Capture faults (HardFault / MemManage / BusFault / UsageFault).
break HalExcHardFault
break HalExcMemFault
break HalExcBusFault

# 3. RF-calibration hang investigation.
break wifi_rf_calibration
break wifi_rf_preprocess
break rf_do_rfpll_single_cal_ln882h
break wifi_rf_image_cal

# 4. Boot milestones.
break main

printf "\n"
printf "=========================================================\n"
printf "  Halted at reset. Breakpoints armed. Type:\n"
printf "    continue         - run until a breakpoint hits\n"
printf "    step / next      - single-step (step=into, next=over)\n"
printf "    info registers   - show CPU registers\n"
printf "    p/x *(volatile uint32_t*)0x40012008  - peek an RF/PHY reg\n"
printf "    bt               - backtrace where you stopped\n"
printf "=========================================================\n\n"

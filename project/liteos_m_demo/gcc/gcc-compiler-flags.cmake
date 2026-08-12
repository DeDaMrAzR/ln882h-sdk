# Reuse the shared GCC compiler flags, but point the linker script at the wifi
# example's ln882h.ld (so we don't maintain a separate copy yet).
include(${LN_SDK_ROOT}/project/wifi_mcu_basic_example/gcc/gcc-compiler-flags.cmake)
set(LINKER_SCRIPT ${LN_SDK_ROOT}/project/wifi_mcu_basic_example/gcc/${CHIP_SERIAL}.ld)

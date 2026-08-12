# =============================================================================
#  project/liteos_m_demo — minimal LiteOS-M kernel bring-up on LN882H (stage 1).
#  Compiles ONLY: LiteOS-M kernel + cortex-m4 arch + OSAL adapter + a tiny main
#  + the LN HAL subset needed for UART/clock. Deliberately excludes lwip/wifi/ble
#  (those move to LiteOS in stage 2). Reuses the wifi example's startup + linker.
#
#  Build: cmake -DUSER_PROJECT=liteos_m_demo ... (the main CMakeLists picks up
#         project/liteos_m_demo/gcc/* automatically via ${USER_PROJECT}).
# =============================================================================
set(LITEOS_M_ROOT ${COMP_KERNEL_DIR}/LiteOS_M CACHE PATH "kernel_liteos_m tree (in-tree under components/kernel)")

# ---- LiteOS-M kernel sources ----
file(GLOB_RECURSE LOS_KERNEL_SRC ${LITEOS_M_ROOT}/kernel/src/*.c)   # includes kernel/src/mm/los_memory.c etc.
set(LOS_ARCH_SRC
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_context.c
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_dispatch.S
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_exc.S
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_interrupt.c
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_timer.c
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_mpu.c
    ${LITEOS_M_ROOT}/arch/arm/common/los_common_interrupt.c
    ${LITEOS_M_ROOT}/utils/los_debug.c   # OsDoExcHook / OsLogLevelCheck
    ${LITEOS_M_ROOT}/utils/los_error.c    # LOS_ErrHandle
    ${LITEOS_M_ROOT}/components/signal/los_signal.c)  # OsSignalTaskContextRestore (called by dispatch.S)
set(LITEOS_ADAPTER_SRC
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_common.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_thread.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_semaphore.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_mutex.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_queue.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_timer.c)

# ---- LN HAL subset (only what the minimal bring-up needs; LOS handles IRQs/GPIO
#      itself, so hal_interrupt/gpio/misc are excluded to avoid CmBacktrace/FreeRTOS pulls)
file(GLOB SERIAL_SRC ${COMP_SERIAL_DIR}/*.c)
set(MCU_SRC
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_uart.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_clock.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_common.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_gpio.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_misc.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_it.c
    ${MCU_LN882X_DIR}/${CHIP_SERIAL}/system_${CHIP_SERIAL}.c)
set(UTILS_SRC
    ${COMP_UTILS_DIR}/debug/log.c
    ${COMP_UTILS_DIR}/runtime/runtime.c
    ${COMP_UTILS_DIR}/fifo/fifobuf.c
    ${COMP_UTILS_DIR}/wrap_stdio.c
    ${COMP_LIBC_STUB_DIR}/newlib_stub.c)

set(PROJ_ALL_SRC
    app/main.c
    startup/startup_ln882h_gcc.c
    ${LN_SDK_ROOT}/project/wifi_mcu_basic_example/bsp/serial_hw.c
    ${LOS_KERNEL_SRC} ${LOS_ARCH_SRC} ${LITEOS_ADAPTER_SRC}
    ${MCU_SRC} ${UTILS_SRC} ${SERIAL_SRC})

add_compile_definitions(__CONFIG_OS_LITEOS_M)

set(TARGET_ELF_NAME ${USER_PROJECT})
add_executable(${TARGET_ELF_NAME}.elf ${PROJ_ALL_SRC})

target_link_libraries(${TARGET_ELF_NAME}.elf PRIVATE
    -T${LINKER_SCRIPT} ${EXTRA_LINK_FLAGS} -lc -lm -lnosys)
target_link_directories(${TARGET_ELF_NAME}.elf PRIVATE ${LN_SDK_ROOT}/lib/gcclib)

include_directories(
    ${LN_SDK_ROOT}/components   # root so utils/debug/log.h resolves
    ${COMP_KERNEL_DIR} ${COMP_KERNEL_DIR}/osal ${COMP_KERNEL_DIR}/LiteOS_M_Adapter
    ${LITEOS_M_ROOT}/kernel/include ${LITEOS_M_ROOT}/arch/include
    ${LITEOS_M_ROOT}/arch/arm/include ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc
    ${LITEOS_M_ROOT}/arch/arm/common ${LITEOS_M_ROOT}/utils ${LITEOS_M_ROOT}/kal
    ${MCU_LN882X_DIR}/${CHIP_SERIAL} ${MCU_LN882X_DIR}/CMSIS_5.3.0
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL} ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/reg
    ${COMP_UTILS_DIR} ${COMP_UTILS_DIR}/runtime ${COMP_UTILS_DIR}/debug ${COMP_UTILS_DIR}/fifo
    ${COMP_LIBC_STUB_DIR} ${COMP_SERIAL_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/cfg                       # demo's own proj_config.h (LiteOS)
    ${LN_SDK_ROOT}/project/wifi_mcu_basic_example/bsp)   # for serial_hw.h
target_include_directories(${TARGET_ELF_NAME}.elf PRIVATE app)

# NOTE: the wifi example's post-build image-packing stage (after_build_gcc.py /
#       mkimage) is NOT included here — it is wifi-project-specific and misbehaves
#       on this minimal layout. The build produces liteos_m_demo.elf; produce a
#       flashable .bin later via: arm-none-eabi-objcopy -O binary <elf> <bin>.

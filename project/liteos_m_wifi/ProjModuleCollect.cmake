##################################  kernel (LiteOS-M)  #########################
# LiteOS-M kernel tree (sibling of the SDK root) + the LN882H OSAL adapter.
set(LITEOS_M_ROOT ${COMP_KERNEL_DIR}/LiteOS_M CACHE PATH "kernel_liteos_m tree (in-tree under components/kernel)")
file(GLOB_RECURSE LOS_KERNEL_SRC ${LITEOS_M_ROOT}/kernel/src/*.c)
set(KERNEL_SRC
    ${LOS_KERNEL_SRC}
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_context.c
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_dispatch.S
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_exc.S
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_interrupt.c
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_timer.c
    ${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc/los_mpu.c
    ${LITEOS_M_ROOT}/arch/arm/common/los_common_interrupt.c
    ${LITEOS_M_ROOT}/utils/los_debug.c
    ${LITEOS_M_ROOT}/utils/los_error.c
    ${LITEOS_M_ROOT}/components/signal/los_signal.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_common.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_thread.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_semaphore.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_mutex.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_queue.c
    ${COMP_KERNEL_DIR}/LiteOS_M_Adapter/liteosm_timer.c
)
include_directories(${COMP_KERNEL_DIR})
include_directories(${COMP_KERNEL_DIR}/osal)
include_directories(${COMP_KERNEL_DIR}/LiteOS_M_Adapter)
include_directories(${LITEOS_M_ROOT}/kernel/include)
include_directories(${LITEOS_M_ROOT}/arch/include)
include_directories(${LITEOS_M_ROOT}/arch/arm/include)
include_directories(${LITEOS_M_ROOT}/arch/arm/cortex-m4/gcc)
include_directories(${LITEOS_M_ROOT}/arch/arm/common)
include_directories(${LITEOS_M_ROOT}/utils)
include_directories(${LITEOS_M_ROOT}/kal)
list(APPEND MODULE_SRC ${KERNEL_SRC})

##################################  LN_AT  #####################################
file(GLOB_RECURSE  LNAT_SRC  ${COMP_LNAT_DIR}/*.c)
include_directories(${COMP_LNAT_DIR})
include_directories(${COMP_LNAT_DIR}/adapter)
include_directories(${COMP_LNAT_DIR}/cmd)
include_directories(${COMP_LNAT_DIR}/parser)
include_directories(${COMP_LNAT_DIR}/transfer)
list(APPEND MODULE_SRC ${LNAT_SRC})

file(GLOB_RECURSE  LNAT_CMD_SRC  ${COMP_LNAT_CMD_DIR}/*.c)
file(GLOB_RECURSE  _NO_NEED_SRCS  ${COMP_LNAT_CMD_DIR}/ota/*.c)
list(REMOVE_ITEM LNAT_CMD_SRC ${_NO_NEED_SRCS})
file(GLOB_RECURSE  _NO_NEED_SRCS  ${COMP_LNAT_CMD_DIR}/bluetooth/*.c)
list(REMOVE_ITEM LNAT_CMD_SRC ${_NO_NEED_SRCS})
include_directories(${COMP_LNAT_CMD_DIR})
list(APPEND MODULE_SRC ${LNAT_CMD_SRC})

###################################  ping  #####################################
file(GLOB_RECURSE  PING_SRC  ${COMP_PING_DIR}/*.c)
include_directories(${COMP_PING_DIR})
list(APPEND MODULE_SRC ${PING_SRC})

###################################  iperf  ####################################
file(GLOB_RECURSE  IPERF_SRC  ${COMP_IPERF_DIR}/*.c)
include_directories(${COMP_IPERF_DIR})
list(APPEND MODULE_SRC ${IPERF_SRC})

###################################   kv   #####################################
file(GLOB_RECURSE  KV_SRC  ${COMP_KV_DIR}/*.c)
include_directories(${COMP_KV_DIR}/kv)
include_directories(${COMP_KV_DIR}/kv_port)
list(APPEND MODULE_SRC ${KV_SRC})

###################################  nvds  #####################################
file(GLOB_RECURSE  NVDS_SRC  ${COMP_NVDS_DIR}/*.c)
include_directories(${COMP_NVDS_DIR})
list(APPEND MODULE_SRC ${NVDS_SRC})

###################################  utils  ####################################
set(UTILS_SRC
    ${COMP_UTILS_DIR}/debug/CmBacktrace/cm_backtrace.c
    ${COMP_UTILS_DIR}/debug/ln_assert.c
    ${COMP_UTILS_DIR}/debug/log.c
    ${COMP_UTILS_DIR}/fifo/fifobuf.c
    ${COMP_UTILS_DIR}/reboot_trace/reboot_trace.c
    ${COMP_UTILS_DIR}/runtime/runtime.c
    ${COMP_UTILS_DIR}/power_mgmt/ln_pm.c

    ${COMP_UTILS_DIR}/ln_psk_calc.c
    ${COMP_UTILS_DIR}/ln_sha1.c
    ${COMP_UTILS_DIR}/ln_aes.c
    ${COMP_UTILS_DIR}/ln_misc.c
    ${COMP_UTILS_DIR}/crc16.c
    ${COMP_UTILS_DIR}/crc32.c
    ${COMP_UTILS_DIR}/system_parameter.c
    ${COMP_UTILS_DIR}/wrap_stdio.c
    ${COMP_UTILS_DIR}/linux_compat/linux_compat_time.c
)

include_directories(${COMP_UTILS_DIR})
include_directories(${COMP_UTILS_DIR}/runtime)
include_directories(${COMP_UTILS_DIR}/reboot_trace)
include_directories(${COMP_UTILS_DIR}/fifo)
include_directories(${COMP_UTILS_DIR}/debug)
include_directories(${COMP_UTILS_DIR}/debug/CmBacktrace)
include_directories(${COMP_UTILS_DIR}/linux_compat)
list(APPEND MODULE_SRC ${UTILS_SRC})

###################################  serial  ###################################
file(GLOB_RECURSE  SERIAL_SRC  ${COMP_SERIAL_DIR}/*.c)
include_directories(${COMP_SERIAL_DIR})
list(APPEND MODULE_SRC ${SERIAL_SRC})

###################################   MCU   ####################################
set(MCU_SRC
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_adc.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_cache.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_common.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_flash.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_qspi.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_uart.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_wdt.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_trng.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_gpio.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_interrupt.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_clock.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_misc.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_ext.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_timer.c
    ${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/hal/hal_efuse.c
    ${MCU_LN882X_DIR}/${CHIP_SERIAL}/system_${CHIP_SERIAL}.c
)

include_directories(${MCU_LN882X_DIR}/${CHIP_SERIAL})
include_directories(${MCU_LN882X_DIR}/CMSIS_5.3.0)
include_directories(${MCU_LN882X_DIR}/driver_${CHIP_SERIAL})
include_directories(${MCU_LN882X_DIR}/driver_${CHIP_SERIAL}/reg)
list(APPEND MODULE_SRC ${MCU_SRC})

###################################   MISC  ####################################
set(MISC_SRC
    ${COMP_WIFI_DIR}/wifi_manager/wifi_manager.c
    ${COMP_WIFI_DIR}/wifi_lib_import/wifi_port.c
    ${COMP_LIBC_STUB_DIR}/newlib_stub.c
)
include_directories(${COMP_WIFI_DIR}/wifi_manager)
include_directories(${COMP_WIFI_DIR}/wifi_lib_import)
include_directories(${COMP_WIFI_DIR}/wifi_lib_export)
list(APPEND MODULE_SRC ${MISC_SRC})
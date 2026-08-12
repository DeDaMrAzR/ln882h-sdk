/**
 * @file   liteosm_debug.h
 * @brief  Debug/assert macros for the LiteOS-M OSAL adapter.
 *         Kernel-agnostic; mirrors FreeRTOS_Adapter/freertos_debug.h.
 *         Copyright (C) LightningSemi. Adapted for OpenHarmony LiteOS-M port.
 */
#ifndef _LITEOSM_DEBUG_H_
#define _LITEOSM_DEBUG_H_

#include <stdio.h>
#include "utils/debug/log.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OS_DBG_ON       0
#define OS_WARN_ON      1
#define OS_ERR_ON       1
#define OS_ABORT_ON     0

#define OS_HANDLE_CHECK     1
#define OS_RESOURCE_TRACE   0

#if defined(__CC_ARM)
    #define arch_fiq_enable()     __enable_fiq()
    #define arch_fiq_disable()    __disable_fiq()
    #define arch_breakpoint(value)  __breakpoint(value)
#elif defined(__GNUC__)
    #define arch_fiq_enable()     __asm volatile("cpsie f" : : : "memory", "cc")
    #define arch_fiq_disable()    __asm volatile("cpsid f" : : : "memory", "cc")
    #define arch_breakpoint(value)  __asm volatile ("bkpt "#value)
#endif

#define sys_abort()         \
    do {                    \
        arch_fiq_disable(); \
        arch_breakpoint(0); \
    } while (0)

#define OS_ABORT()      sys_abort()

/* (sn)printf formatters for some types */
#define OS_BASETYPE_F   "ld"
#define OS_HANDLE_F     "p"
#define OS_TIME_F       "u"

#define OS_LOG(flags, ...)            \
    do {                              \
        if (flags)                    \
            log_printf(__VA_ARGS__);  \
    } while (0)

#define OS_DBG(...)     OS_LOG(OS_DBG_ON, "[os] "__VA_ARGS__)
#define OS_WARN(...)    OS_LOG(OS_WARN_ON, "[os WARN] "__VA_ARGS__)
#define OS_ERR(...)                                                  \
    do {                                                             \
        OS_LOG(OS_ERR_ON, "[os ERR] %s():%d, ", __func__, __LINE__); \
        OS_LOG(OS_ERR_ON,  __VA_ARGS__);                             \
        if (OS_ABORT_ON)                                             \
            OS_ABORT();                                              \
    } while (0)

#define OS_HANDLE_ASSERT(exp, handle)                                \
    if (OS_HANDLE_CHECK && !(exp)) {                                 \
        OS_LOG(OS_ERR_ON, "[os ERR] %s():%d, ", __func__, __LINE__); \
        OS_LOG(OS_ERR_ON,  "handle %p\r\n", handle);                 \
        if (OS_ABORT_ON)                                             \
            OS_ABORT();                                              \
        return OS_E_PARAM;                                           \
    }

#ifdef __cplusplus
}
#endif
#endif /* _LITEOSM_DEBUG_H_ */

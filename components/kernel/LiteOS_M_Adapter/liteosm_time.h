/**
 * @file   liteosm_time.h
 * @brief  LN882H OSAL time API on LiteOS-M (LOS native).
 *         Mirrors FreeRTOS_Adapter/freertos_time.h.
 */
#ifndef _KERNEL_OS_LITEOSM_OS_TIME_H_
#define _KERNEL_OS_LITEOSM_OS_TIME_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "los_tick.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OS_MSEC_PER_SEC     1000U
#define OS_USEC_PER_MSEC    1000U
#define OS_USEC_PER_SEC     1000000U

/* tick rate from LOS config (default 1000 to match the original FreeRTOS build) */
#ifndef LOSCFG_BASE_CORE_TICK_PER_SECOND
#define LOSCFG_BASE_CORE_TICK_PER_SECOND 1000
#endif
#define OS_HZ               LOSCFG_BASE_CORE_TICK_PER_SECOND
#define OS_TICK             (OS_USEC_PER_SEC / OS_HZ)

#define OS_GetTicks()       ((uint32_t)LOS_TickCountGet())
#define OS_GetTime()        (OS_GetTicks() / OS_HZ)

#define OS_SecsToTicks(sec)     ((uint32_t)(sec) * OS_HZ)
#define OS_MSecsToTicks(msec)   ((uint32_t)(msec) * (OS_USEC_PER_MSEC / OS_TICK))
#define OS_TicksToMSecs(t)      ((uint32_t)(t) / (OS_USEC_PER_MSEC / OS_TICK))
#define OS_TicksToSecs(t)       ((uint32_t)(t) / (OS_USEC_PER_SEC / OS_TICK))

#define OS_GetJiffies()         OS_GetTicks()
#define OS_SecsToJiffies(sec)   OS_SecsToTicks(sec)
#define OS_MSecsToJiffies(msec) OS_MSecsToTicks(msec)
#define OS_JiffiesToMSecs(j)    OS_TicksToMSecs(j)
#define OS_JiffiesToSecs(j)     OS_TicksToSecs(j)

#define OS_MsDelay(msec)        (void)LOS_TaskDelay((UINT32)OS_MSecsToTicks(msec))
#define OS_Delay(sec)           OS_MsDelay((sec) * OS_MSEC_PER_SEC)
#define OS_SecDelay(sec)        OS_Delay(sec)

#define OS_TimeAfter(a, b)              ((int32_t)(b) - (int32_t)(a) < 0)
#define OS_TimeBefore(a, b)             OS_TimeAfter(b, a)
#define OS_TimeAfterEqual(a, b)         ((int32_t)(a) - (int32_t)(b) >= 0)
#define OS_TimeBeforeEqual(a, b)        OS_TimeAfterEqual(b, a)

#define OS_Rand32()    ((uint32_t)LOS_TickCountGet() ^ (uint32_t)(uintptr_t)&g_ln_liteos_mem_pool)

/* Convert a millisecond wait into LOS ticks. OS_WAIT_FOREVER / 0 handled. */
__STATIC_INLINE uint32_t OS_CalcWaitTicks(OS_Time_t msec)
{
    if (msec == OS_WAIT_FOREVER) {
        return OS_WAIT_FOREVER;   /* == LOS_WAIT_FOREVER (0xFFFFFFFF) */
    } else if (msec != 0) {
        uint32_t tick = OS_MSecsToTicks(msec);
        return (tick == 0) ? 1 : tick;
    }
    return 0;   /* == LOS_NO_WAIT */
}

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_TIME_H_ */

/**
 * @file   liteosm_timer.h
 * @brief  LN882H OSAL software-timer API on LiteOS-M (LOS native).
 *         Copyright (C) LightningSemi. Adapted for OpenHarmony LiteOS-M port.
 */
#ifndef _KERNEL_OS_LITEOSM_OS_TIMER_H_
#define _KERNEL_OS_LITEOSM_OS_TIMER_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "./LiteOS_M_Adapter/liteosm_time.h"
#include "los_swtmr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Keep FreeRTOS-facing enum values (0/1); mapped to LOS modes inside the .c. */
typedef enum {
    OS_TIMER_ONCE     = 0,
    OS_TIMER_PERIODIC = 1
} OS_TimerType;

typedef void (*OS_TimerCallback_t)(void *);

typedef UINT32 OS_TimerHandle_t;

typedef struct OS_Timer {
    OS_TimerHandle_t    handle;
    OS_TimerCallback_t  cb;
    void               *arg;
    OS_TimerType        type;
    uint8_t             active;   /* tracked locally; LOS has no IsActive API */
} OS_Timer_t;

OS_Status OS_TimerCreate(OS_Timer_t *timer, OS_TimerType type,
                         OS_TimerCallback_t cb, void *arg, OS_Time_t periodMS);
OS_Status OS_TimerDelete(OS_Timer_t *timer);
OS_Status OS_TimerStart(OS_Timer_t *timer);
OS_Status OS_TimerChangePeriod(OS_Timer_t *timer, OS_Time_t periodMS);
OS_Status OS_TimerStop(OS_Timer_t *timer);

__STATIC_INLINE int  OS_TimerIsValid(OS_Timer_t *timer)   { return (timer->handle != OS_INVALID_HANDLE); }
__STATIC_INLINE void OS_TimerSetInvalid(OS_Timer_t *timer){ timer->handle = OS_INVALID_HANDLE; }
__STATIC_INLINE int  OS_TimerIsActive(OS_Timer_t *timer)  { return timer->active; }

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_TIMER_H_ */

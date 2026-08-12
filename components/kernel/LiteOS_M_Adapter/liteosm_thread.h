/**
 * @file   liteosm_thread.h
 * @brief  LN882H OSAL thread API on LiteOS-M (LOS native).
 *         Mirrors FreeRTOS_Adapter/freertos_thread.h (identical OS_* contract).
 */
#ifndef _KERNEL_OS_LITEOSM_OS_THREAD_H_
#define _KERNEL_OS_LITEOSM_OS_THREAD_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "./LiteOS_M_Adapter/liteosm_time.h"
#include "los_task.h"

#ifdef __cplusplus
extern "C" {
#endif

/* OS_Priority(0..6, higher = more important) is mapped to a LOS task priority
 * (0..31, lower = higher) inside liteosm_thread.c::os_priority_to_los(). */
#define OS_THREAD_PRIO_SYS_CTRL  OS_PRIORITY_ABOVE_NORMAL
#define OS_THREAD_PRIO_LWIP      OS_PRIORITY_NORMAL
#define OS_THREAD_PRIO_CONSOLE   OS_PRIORITY_REAL_TIME
#define OS_THREAD_PRIO_APP       OS_PRIORITY_NORMAL

typedef void (*OS_ThreadEntry_t)(void *);   /* same shape as FreeRTOS TaskFunction_t */
typedef UINT32 OS_ThreadHandle_t;           /* LOS task ID */

typedef struct OS_Thread {
    OS_ThreadHandle_t handle;
} OS_Thread_t;

OS_Status OS_ThreadCreate(OS_Thread_t *thread, const char *name,
                          OS_ThreadEntry_t entry, void *arg,
                          OS_Priority priority, uint32_t stackSize);
OS_Status OS_ThreadDelete(OS_Thread_t *thread);

__STATIC_INLINE int  OS_ThreadIsValid(OS_Thread_t *thread)         { return (thread->handle != (OS_ThreadHandle_t)OS_INVALID_HANDLE); }
__STATIC_INLINE void OS_ThreadSetInvalid(OS_Thread_t *thread)      { thread->handle = (OS_ThreadHandle_t)OS_INVALID_HANDLE; }
__STATIC_INLINE void OS_ThreadSleep(OS_Time_t msec)                { (void)LOS_TaskDelay((UINT32)OS_MSecsToTicks(msec)); }
__STATIC_INLINE void OS_ThreadYield(void)                          { (void)LOS_TaskYield(); }
__STATIC_INLINE OS_ThreadHandle_t OS_ThreadGetCurrentHandle(void) { return (OS_ThreadHandle_t)LOS_CurTaskIDGet(); }
__STATIC_INLINE void OS_ThreadStartScheduler(void)                 { (void)LOS_Start(); }
__STATIC_INLINE void OS_ThreadSuspendScheduler(void)               { LOS_TaskLock(); }
__STATIC_INLINE void OS_ThreadResumeScheduler(void)                { LOS_TaskUnlock(); }
__STATIC_INLINE int  OS_ThreadIsSchedulerRunning(void)             { return 1; /* TODO: LOS has no direct API */ }

uint32_t OS_ThreadGetStackMinFreeSize(OS_Thread_t *thread);

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_THREAD_H_ */

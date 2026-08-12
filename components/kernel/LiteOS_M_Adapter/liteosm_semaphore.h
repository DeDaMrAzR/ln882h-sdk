/**
 * @file   liteosm_semaphore.h
 * @brief  LN882H OSAL semaphore API on LiteOS-M (LOS native).
 */
#ifndef _KERNEL_OS_LITEOSM_OS_SEMAPHORE_H_
#define _KERNEL_OS_LITEOSM_OS_SEMAPHORE_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "./LiteOS_M_Adapter/liteosm_time.h"
#include "los_sem.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OS_Semaphore {
    UINT32 handle;
} OS_Semaphore_t;

OS_Status OS_SemaphoreCreate(OS_Semaphore_t *sem, uint32_t initCount, uint32_t maxCount);
OS_Status OS_SemaphoreCreateBinary(OS_Semaphore_t *sem);
OS_Status OS_SemaphoreDelete(OS_Semaphore_t *sem);
OS_Status OS_SemaphoreWait(OS_Semaphore_t *sem, OS_Time_t waitMS);
OS_Status OS_SemaphoreRelease(OS_Semaphore_t *sem);
uint32_t  OS_SemaphoreGetCount(OS_Semaphore_t *sem);

__STATIC_INLINE int  OS_SemaphoreIsValid(OS_Semaphore_t *sem)  { return (sem->handle != OS_INVALID_HANDLE); }
__STATIC_INLINE void OS_SemaphoreSetInvalid(OS_Semaphore_t *sem){ sem->handle = OS_INVALID_HANDLE; }

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_SEMAPHORE_H_ */

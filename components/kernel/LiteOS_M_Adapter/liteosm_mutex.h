/**
 * @file   liteosm_mutex.h
 * @brief  LN882H OSAL mutex API on LiteOS-M (LOS native).
 *         Copyright (C) LightningSemi. Adapted for OpenHarmony LiteOS-M port.
 */
#ifndef _KERNEL_OS_LITEOSM_OS_MUTEX_H_
#define _KERNEL_OS_LITEOSM_OS_MUTEX_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "./LiteOS_M_Adapter/liteosm_time.h"
#include "./LiteOS_M_Adapter/liteosm_thread.h"
#include "los_mux.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OS_Mutex {
    UINT32 handle;
} OS_Mutex_t;

OS_Status OS_MutexCreate(OS_Mutex_t *mutex);
OS_Status OS_MutexDelete(OS_Mutex_t *mutex);
OS_Status OS_MutexLock(OS_Mutex_t *mutex, OS_Time_t waitMS);
OS_Status OS_MutexUnlock(OS_Mutex_t *mutex);

OS_Status OS_RecursiveMutexCreate(OS_Mutex_t *mutex);
OS_Status OS_RecursiveMutexLock(OS_Mutex_t *mutex, OS_Time_t waitMS);
OS_Status OS_RecursiveMutexUnlock(OS_Mutex_t *mutex);

__STATIC_INLINE OS_Status OS_RecursiveMutexDelete(OS_Mutex_t *mutex) { return OS_MutexDelete(mutex); }
__STATIC_INLINE int  OS_MutexIsValid(OS_Mutex_t *mutex)              { return (mutex->handle != OS_INVALID_HANDLE); }
__STATIC_INLINE void OS_MutexSetInvalid(OS_Mutex_t *mutex)           { mutex->handle = OS_INVALID_HANDLE; }
/* TODO: LOS exposes no mutex-owner query; return invalid until wired. */
__STATIC_INLINE OS_ThreadHandle_t OS_MutexGetOwner(OS_Mutex_t *mutex) { (void)mutex; return (OS_ThreadHandle_t)OS_INVALID_HANDLE; }

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_MUTEX_H_ */

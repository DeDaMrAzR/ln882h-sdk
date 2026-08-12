/**
 * @file   liteosm_mutex.c
 * @brief  LN882H OSAL mutex implementation on LiteOS-M (LOS native).
 *
 *         LiteOS LOS_Mux supports recursive locking by the owner natively
 *         (tracks muxCount + owner), so both OS_Mutex* and OS_RecursiveMutex*
 *         map to the same LOS_Mux* calls. (Verify recursive behavior at stage 2.)
 */
#include "./LiteOS_M_Adapter/liteosm_mutex.h"

OS_Status OS_MutexCreate(OS_Mutex_t *mutex)
{
    if (mutex == NULL) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_MuxCreate(&mutex->handle));
}

OS_Status OS_MutexDelete(OS_Mutex_t *mutex)
{
    if (mutex == NULL || mutex->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_MuxDelete(mutex->handle));
}

OS_Status OS_MutexLock(OS_Mutex_t *mutex, OS_Time_t waitMS)
{
    UINT32 ret;
    if (mutex == NULL || mutex->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    ret = LOS_MuxPend(mutex->handle, OS_CalcWaitTicks(waitMS));
    return (ret == LOS_OK) ? OS_OK : OS_FAIL;
}

OS_Status OS_MutexUnlock(OS_Mutex_t *mutex)
{
    if (mutex == NULL || mutex->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_MuxPost(mutex->handle));
}

OS_Status OS_RecursiveMutexCreate(OS_Mutex_t *mutex)            { return OS_MutexCreate(mutex); }
OS_Status OS_RecursiveMutexLock(OS_Mutex_t *m, OS_Time_t waitMS){ return OS_MutexLock(m, waitMS); }
OS_Status OS_RecursiveMutexUnlock(OS_Mutex_t *mutex)            { return OS_MutexUnlock(mutex); }

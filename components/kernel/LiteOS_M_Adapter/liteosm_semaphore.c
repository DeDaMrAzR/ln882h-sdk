/**
 * @file   liteosm_semaphore.c
 * @brief  LN882H OSAL semaphore implementation on LiteOS-M (LOS native).
 */
#include "./LiteOS_M_Adapter/liteosm_semaphore.h"

OS_Status OS_SemaphoreCreate(OS_Semaphore_t *sem, uint32_t initCount, uint32_t maxCount)
{
    (void)maxCount;   /* LOS counting semaphore max is fixed (0xFFFF); maxCount ignored */
    if (sem == NULL) {
        return OS_E_PARAM;
    }
    return (LOS_SemCreate((UINT16)initCount, &sem->handle) == LOS_OK) ? OS_OK : OS_FAIL;
}

OS_Status OS_SemaphoreCreateBinary(OS_Semaphore_t *sem)
{
    if (sem == NULL) {
        return OS_E_PARAM;
    }
    /* FreeRTOS xSemaphoreCreateBinary() starts EMPTY; mirror that with count 0. */
    return (LOS_BinarySemCreate(0, &sem->handle) == LOS_OK) ? OS_OK : OS_FAIL;
}

OS_Status OS_SemaphoreDelete(OS_Semaphore_t *sem)
{
    if (sem == NULL || sem->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_SemDelete(sem->handle));
}

OS_Status OS_SemaphoreWait(OS_Semaphore_t *sem, OS_Time_t waitMS)
{
    UINT32 ret;
    if (sem == NULL || sem->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    if (OS_IsISRContext() && waitMS != 0) {
        return OS_E_ISR;   /* LOS has no FromISR pend variant exposed here */
    }
    ret = LOS_SemPend(sem->handle, OS_CalcWaitTicks(waitMS));
    /* FreeRTOS_Adapter returns OS_E_TIMEOUT on any take failure */
    return (ret == LOS_OK) ? OS_OK : OS_E_TIMEOUT;
}

OS_Status OS_SemaphoreRelease(OS_Semaphore_t *sem)
{
    if (sem == NULL || sem->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_SemPost(sem->handle));
}

uint32_t OS_SemaphoreGetCount(OS_Semaphore_t *sem)
{
    /* TODO: LOS has no direct semaphore count getter. */
    (void)sem;
    return 0;
}

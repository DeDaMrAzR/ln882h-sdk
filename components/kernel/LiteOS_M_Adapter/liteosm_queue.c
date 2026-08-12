/**
 * @file   liteosm_queue.c
 * @brief  LN882H OSAL queue implementation on LiteOS-M (LOS native).
 */
#include "./LiteOS_M_Adapter/liteosm_queue.h"

OS_Status OS_QueueCreate(OS_Queue_t *queue, uint32_t queueLen, uint32_t itemSize)
{
    if (queue == NULL) {
        return OS_E_PARAM;
    }
    queue->itemSize = itemSize;
    /* LOS_QueueCreate(name, len, &queueID, flags, maxMsgSize); flags = 0 */
    if (LOS_QueueCreate("lnq", (UINT16)queueLen, &queue->handle, 0, (UINT16)itemSize) != LOS_OK) {
        return OS_FAIL;
    }
    return OS_OK;
}

OS_Status OS_QueueDelete(OS_Queue_t *queue)
{
    if (queue == NULL || queue->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_QueueDelete(queue->handle));
}

OS_Status OS_QueueSend(OS_Queue_t *queue, const void *item, OS_Time_t waitMS)
{
    UINT32 ret;
    if (queue == NULL || queue->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    ret = LOS_QueueWriteCopy(queue->handle, (VOID *)item, queue->itemSize, OS_CalcWaitTicks(waitMS));
    return (ret == LOS_OK) ? OS_OK : OS_FAIL;
}

OS_Status OS_QueueSendToFront(OS_Queue_t *queue, const void *item, OS_Time_t waitMS)
{
    UINT32 ret;
    if (queue == NULL || queue->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    ret = LOS_QueueWriteHeadCopy(queue->handle, (VOID *)item, queue->itemSize, OS_CalcWaitTicks(waitMS));
    return (ret == LOS_OK) ? OS_OK : OS_FAIL;
}

OS_Status OS_QueueReceive(OS_Queue_t *queue, void *item, OS_Time_t waitMS)
{
    UINT32 ret;
    UINT32 size;
    if (queue == NULL || queue->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    size = queue->itemSize;
    ret = LOS_QueueReadCopy(queue->handle, (VOID *)item, &size, OS_CalcWaitTicks(waitMS));
    return (ret == LOS_OK) ? OS_OK : OS_FAIL;
}

int OS_QueueMessagesWaiting(OS_Queue_t *queue)
{
    /* TODO: LOS_QueueInfoGet exposes message count; wire when a caller needs it. */
    (void)queue;
    return 0;
}

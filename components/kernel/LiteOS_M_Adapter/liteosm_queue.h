/**
 * @file   liteosm_queue.h
 * @brief  LN882H OSAL queue API on LiteOS-M (LOS native).
 *         Copyright (C) LightningSemi. Adapted for OpenHarmony LiteOS-M port.
 *
 * @note   LOS_Queue copy-variants copy fixed-size items, matching FreeRTOS queues.
 *         itemSize is stored in OS_Queue_t because LOS_QueueWriteCopy needs it per
 *         call (FreeRTOS stores it inside the queue handle instead).
 */
#ifndef _KERNEL_OS_LITEOSM_OS_QUEUE_H_
#define _KERNEL_OS_LITEOSM_OS_QUEUE_H_

#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "./LiteOS_M_Adapter/liteosm_time.h"
#include "los_queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OS_Queue {
    UINT32   handle;
    uint32_t itemSize;   /* cached so Write/ReadCopy can pass it each call */
} OS_Queue_t;

OS_Status OS_QueueCreate(OS_Queue_t *queue, uint32_t queueLen, uint32_t itemSize);
OS_Status OS_QueueDelete(OS_Queue_t *queue);
OS_Status OS_QueueSend(OS_Queue_t *queue, const void *item, OS_Time_t waitMS);
OS_Status OS_QueueSendToFront(OS_Queue_t *queue, const void *item, OS_Time_t waitMS);
OS_Status OS_QueueReceive(OS_Queue_t *queue, void *item, OS_Time_t waitMS);
int OS_QueueMessagesWaiting(OS_Queue_t *queue);

__STATIC_INLINE int  OS_QueueIsValid(OS_Queue_t *queue)   { return (queue->handle != OS_INVALID_HANDLE); }
__STATIC_INLINE void OS_QueueSetInvalid(OS_Queue_t *queue){ queue->handle = OS_INVALID_HANDLE; }

/* Message queue = queue whose items are pointers (sizeof void*). */
__STATIC_INLINE OS_Status OS_MsgQueueCreate(OS_Queue_t *queue, uint32_t queueLen)   { return OS_QueueCreate(queue, queueLen, sizeof(void *)); }
__STATIC_INLINE OS_Status OS_MsgQueueDelete(OS_Queue_t *queue)                      { return OS_QueueDelete(queue); }
__STATIC_INLINE OS_Status OS_MsgQueueSend(OS_Queue_t *queue, void *msg, OS_Time_t waitMS)       { return OS_QueueSend(queue, &msg, waitMS); }
__STATIC_INLINE OS_Status OS_MsgQueueReceive(OS_Queue_t *queue, void **msg, OS_Time_t waitMS)   { return OS_QueueReceive(queue, msg, waitMS); }

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_QUEUE_H_ */

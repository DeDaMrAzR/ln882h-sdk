/**
 * @file   liteosm_thread.c
 * @brief  LN882H OSAL thread implementation on LiteOS-M (LOS native).
 */
#include <string.h>
#include "./LiteOS_M_Adapter/liteosm_thread.h"

/* OS_Priority(0..6, higher = more important) -> LOS prio(0..31, lower = higher).
 * Spreads app tasks across 7..31, leaving 0..6 for LOS-internal high-prio tasks.
 * Tunable; assumes a 32-level LOS priority config. */
static UINT16 os_priority_to_los(OS_Priority p)
{
    switch (p) {
        case OS_PRIORITY_REAL_TIME:    return 7;
        case OS_PRIORITY_HIGH:         return 11;
        case OS_PRIORITY_ABOVE_NORMAL: return 15;
        case OS_PRIORITY_NORMAL:       return 19;
        case OS_PRIORITY_BELOW_NORMAL: return 23;
        case OS_PRIORITY_LOW:          return 27;
        case OS_PRIORITY_IDLE:
        default:                       return 31;
    }
}

OS_Status OS_ThreadCreate(OS_Thread_t *thread, const char *name,
                          OS_ThreadEntry_t entry, void *arg,
                          OS_Priority priority, uint32_t stackSize)
{
    TSK_INIT_PARAM_S param;

    if (thread == NULL || entry == NULL) {
        return OS_E_PARAM;
    }

    memset(&param, 0, sizeof(param));
    /* On 32-bit Cortex-M4F the LOS entry arg (UINT32) and the SDK entry arg (void *)
     * share the same r0 register, so a cast is ABI-safe here. */
    param.pfnTaskEntry = (TSK_ENTRY_FUNC)entry;
    param.uwArg        = (UINT32)(UINTPTR)arg;
    param.pcName       = (CHAR *)name;
    param.usTaskPrio   = os_priority_to_los(priority);
    param.uwStackSize  = (UINT32)stackSize;
    param.stackAddr    = 0;          /* LOS allocates the stack from the system pool */
    param.uwResved     = 0;

    if (LOS_TaskCreate(&thread->handle, &param) != LOS_OK) {
        return OS_FAIL;
    }
    return OS_OK;
}

OS_Status OS_ThreadDelete(OS_Thread_t *thread)
{
    if (thread == NULL || thread->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    return OS_StatusFromLos(LOS_TaskDelete(thread->handle));
}

uint32_t OS_ThreadGetStackMinFreeSize(OS_Thread_t *thread)
{
    /* TODO: LOS_TaskInfoGet -> TSK_INFO_S stack waterline. */
    (void)thread;
    return 0;
}

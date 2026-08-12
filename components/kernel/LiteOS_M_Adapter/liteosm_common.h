/**
 * @file   liteosm_common.h
 * @brief  LN882H OSAL -> LiteOS-M (LOS native API) adapter: common types/macros.
 *         Mirrors FreeRTOS_Adapter/freertos_common.h with identical OS_* contract,
 *         but the backend is LiteOS-M NATIVE API (LOS_*), not CMSIS-RTOS2.
 *
 *         Requires kernel_liteos_m headers (los_*.h). Selected via macro
 *         __CONFIG_OS_LITEOS_M in osal.h; off by default.
 *
 *         Copyright (C) LightningSemi Technology Co., Ltd. Original OSAL design.
 *         Adapted for the OpenHarmony LiteOS-M port.
 */
#ifndef _KERNEL_OS_LITEOSM_OS_COMMON_H_
#define _KERNEL_OS_LITEOSM_OS_COMMON_H_

#include "ln882h.h"
#include "ln_types.h"
#include "los_compiler.h"   /* provides UINT32/VOID/UINTPTR + LOS_OK (no los_typedef/los_errno in this tree) */
#include "los_memory.h"
#include "los_interrupt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- priority / status / time: identical contract ---------- */
typedef enum {
    OS_PRIORITY_IDLE         = 0,
    OS_PRIORITY_LOW          = 1,
    OS_PRIORITY_BELOW_NORMAL = 2,
    OS_PRIORITY_NORMAL       = 3,
    OS_PRIORITY_ABOVE_NORMAL = 4,
    OS_PRIORITY_HIGH         = 5,
    OS_PRIORITY_REAL_TIME    = 6
} OS_Priority;

/* LiteOS los_compiler.h defines legacy status macros (OS_FAIL/OS_ERROR/OS_INVALID,
 * and OS_OK may surface via transitives) that clash with the OS_Status enum names
 * below. Drop them here; LOS kernel code lives in separate translation units and
 * keeps its own copies, so this only affects the adapter. */
#ifdef OS_OK
#undef OS_OK
#endif
#ifdef OS_FAIL
#undef OS_FAIL
#endif
#ifdef OS_ERROR
#undef OS_ERROR
#endif
#ifdef OS_INVALID
#undef OS_INVALID
#endif

typedef enum {
    OS_OK        = 0,
    OS_FAIL      = -1,
    OS_E_NOMEM   = -2,
    OS_E_PARAM   = -3,
    OS_E_TIMEOUT = -4,
    OS_E_ISR     = -5,
} OS_Status;

typedef uint32_t OS_Time_t;

#define OS_WAIT_FOREVER        0xffffffffU
#define OS_SEMAPHORE_MAX_COUNT 0xffffffffU
/* LOS handles are UINT32 indices where 0 is a VALID id, so use an out-of-range
 * sentinel (instead of NULL) as the "invalid handle" marker. */
#define OS_INVALID_HANDLE      0xFFFFFFFFU

/* ---------- memory: LiteOS-M heap pool (set in stage-1 LOS_MemInit) ---------- */
extern void *g_ln_liteos_mem_pool;
void OS_DefineHeapRegions(void);
int  OS_HeapSizeGet(void);

__STATIC_INLINE int OS_IsISRContext(void) { return __get_IPSR(); }

#define OS_Malloc(l)            LOS_MemAlloc(g_ln_liteos_mem_pool, (l))
#define OS_Realloc(p, l)        LOS_MemRealloc(g_ln_liteos_mem_pool, (p), (l))
#define OS_Free(p)              LOS_MemFree(g_ln_liteos_mem_pool, (p))
/* LiteOS-M has no single "free heap size" API; query via LOS_MemInfoGet. */
__STATIC_INLINE uint32_t OS_GetFreeHeapSize(void)
{
    LOS_MEM_POOL_STATUS status = {0};
    (void)LOS_MemInfoGet(g_ln_liteos_mem_pool, &status);
    return status.totalFreeSize;
}

/* ---------- critical sections: global nesting over LOS_IntLock/Restore ---------- */
#define OS_CPSR_ALLOC()
extern volatile UINT32 g_ln_crit_nest;
extern volatile UINT32 g_ln_crit_save;
#define OS_ENTER_CRITICAL()            do { if (g_ln_crit_nest == 0) g_ln_crit_save = LOS_IntLock(); g_ln_crit_nest++; } while (0)
#define OS_EXIT_CRITICAL()             do { if (g_ln_crit_nest > 0) { g_ln_crit_nest--; if (g_ln_crit_nest == 0) LOS_IntRestore(g_ln_crit_save); } } while (0)
#define OS_ENTER_CRITICAL_FROM_ISR()   LOS_IntLock()
#define OS_EXIT_CRITICAL_FROM_ISR(x)   LOS_IntRestore((UINT32)(x))
#define OS_DISABLE_INTERRUPTS()        LOS_IntLock()
#define OS_ENABLE_INTERRUPTS()         LOS_IntUnLock()

/* Map a LOS return code (UINT32) to OS_Status. LOS_OK==0 success; else generic fail.
 * (Upper layers do not depend on fine-grained LOS errno here.) */
__STATIC_INLINE OS_Status OS_StatusFromLos(UINT32 ret)
{
    return (ret == LOS_OK) ? OS_OK : OS_FAIL;
}

#ifdef __cplusplus
}
#endif
#endif /* _KERNEL_OS_LITEOSM_OS_COMMON_H_ */

/**
 * @file   liteosm_common.c
 * @brief  Globals + small stubs for the LiteOS-M OSAL adapter.
 */
#include "./LiteOS_M_Adapter/liteosm_common.h"
#include "los_task.h"
#include "los_memory.h"

/* heap0 region provided by ln882h.ld (same linker symbols FreeRTOS_Adapter uses). */
#if defined(__GNUC__)
extern void *heap0_start;
extern void *heap0_end;
#define LN_HEAP0_START   ((void *)&heap0_start)
#define LN_HEAP0_END     ((void *)&heap0_end)
#endif

/* critical-section nesting state (single-core Cortex-M4F) */
volatile UINT32 g_ln_crit_nest = 0;
volatile UINT32 g_ln_crit_save = 0;

/* heap pool pointer; assigned in stage-1 LOS_MemInit over heap0_start~heap0_end */
void *g_ln_liteos_mem_pool = NULL;

void OS_DefineHeapRegions(void)
{
    /* LOS_KernelInit() runs OsMemSystemInit(); with LOSCFG_SYS_EXTERNAL_HEAP=1
     * (target_config.h) it initializes the LN heap0 region as the system pool
     * (m_aucSysMem0 == heap0_start). Just point the OSAL pool at that same pool.
     * Equivalent to FreeRTOS heap_5 vPortDefineHeapRegions. */
    if (LOS_KernelInit() != LOS_OK) {
        return;
    }
    g_ln_liteos_mem_pool = LN_HEAP0_START;   /* == m_aucSysMem0 */
}

int OS_HeapSizeGet(void)
{
#if defined(__GNUC__)
    return (int)((UINT8 *)LN_HEAP0_END - (UINT8 *)LN_HEAP0_START);
#else
    return 0;
#endif
}

/* ---- errno (simple global; LOS has no FreeRTOS-style TLS) ---- */
static int g_ln_os_errno = 0;
int  OS_GetErrno(void)        { return g_ln_os_errno; }
void OS_SetErrno(int err)     { g_ln_os_errno = err; }

/* ---- cpu usage stub ---- */
uint16_t osGetCPUUsage(void)
{
    /* TODO: implement via LOS task runtime stats if needed. */
    return 0;
}

/* ---- SysTick ISR ----
 * The LOS cortex-m4 arch ships only a WEAK no-op SysTick_Handler (los_interrupt.c)
 * and, with LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0, does not wire a tick handler
 * into the vector table. Provide the real one here: STRONG, so it overrides both
 * the weak stub in startup_ln882h_gcc.c (while(1)) and LOS's weak no-op. On each
 * SysTick (1 kHz) it drives the LOS tick count, scheduler time-slice and swtMRs. */
extern void OsTickHandler(void);
void SysTick_Handler(void)
{
    OsTickHandler();
}

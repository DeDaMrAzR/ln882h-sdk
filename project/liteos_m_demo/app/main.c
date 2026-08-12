/**
 * @file   main.c
 * @brief  LN882H LiteOS-M minimal bring-up (stage 1).
 *
 *         Goal: prove LiteOS-M boots on LN882H — scheduler runs, tasks switch,
 *         and the Cortex-M4F hardware FPU is exercised correctly.
 *
 *         TODO (boot-critical, next step): the startup vector table
 *         (startup_ln882h_gcc.c) must route PendSV/SVC/SysTick/HardFault to the
 *         LiteOS handlers (HalPendSV / HalExcSvcCall / SysTick_Handler /
 *         HalExcHardFault). Until then this will hard-fault on the first switch.
 *
 *         TODO: confirm exact LN882H clock + UART init calls (mirror the wifi
 *         example's main.c) — placeholders below.
 */
#include "ln882h.h"
#include "hal_clock.h"
#include "hal_uart.h"
#include "hal_it.h"
#include "utils/debug/log.h"
#include "osal.h"        /* -> LiteOS_M_Adapter via __CONFIG_OS_LITEOS_M */
#include "los_task.h"
#include "los_memory.h"

/* heap region symbols provided by ln882h.ld.
 * heap0_start is also declared (as void *) in target_config.h, pulled in via
 * los_task.h -> los_config.h; keep these declarations compatible (void *). */
extern void *heap0_start;
extern void *heap0_end;
/* adapter's pool pointer (defined in liteosm_common.c) */
extern VOID *g_ln_liteos_mem_pool;

static OS_Thread_t g_task_float;
static OS_Thread_t g_task_counter;

static void task_float(void *arg)
{
    (void)arg;
    volatile float f = 1.0f;
    for (;;) {
        f = f * 1.5f + 0.25f;   /* exercise the hardware FPU across a switch */
        LOG(LOG_LVL_INFO, "[liteos] task_float tick=%u f=%.2f\r\n",
            (unsigned)OS_GetTicks(), (double)f);
        OS_ThreadSleep(500);
    }
}

static void task_counter(void *arg)
{
    (void)arg;
    unsigned n = 0;
    for (;;) {
        LOG(LOG_LVL_INFO, "[liteos] counter=%u freeheap=%u\r\n",
            n++, (unsigned)OS_GetFreeHeapSize());
        OS_ThreadSleep(1000);
    }
}

int main(void)
{
    /* ---- LN882H early init (mirror wifi_mcu_basic_example main.c, minus wifi/ble) ---- */
    SetSysClock();                        /* PLL -> 160 MHz, sets SystemCoreClock */
    set_interrupt_priority();             /* NVIC priority table */
    switch_global_interrupt(HAL_ENABLE);  /* enable global IRQs (LOS tick/scheduler need them) */
    log_init();                           /* UART + log so LOG() reaches the serial console */

    LOG(LOG_LVL_INFO, "==== LN882H LiteOS-M bring-up ====\r\n");

    /* 1) LiteOS kernel init */
    if (LOS_KernelInit() != LOS_OK) {
        LOG(LOG_LVL_ERROR, "LOS_KernelInit failed\r\n");
    }

    /* 2) memory pool over the heap0 region (in-place init; LOS_MemInit returns
     *    a status, the pool address itself is heap0_start). */
    {
        UINT32 poolSize = (UINT32)((UINT8 *)heap0_end - (UINT8 *)heap0_start);
        if (LOS_MemInit((VOID *)heap0_start, poolSize) != LOS_OK) {
            LOG(LOG_LVL_ERROR, "LOS_MemInit failed\r\n");
        }
        g_ln_liteos_mem_pool = (VOID *)heap0_start;
    }

    /* 3) create demo tasks */
    OS_ThreadCreate(&g_task_float,   "float",   task_float,   NULL, OS_PRIORITY_NORMAL, 1024);
    OS_ThreadCreate(&g_task_counter, "counter", task_counter, NULL, OS_PRIORITY_NORMAL, 1024);

    /* 4) start scheduler (never returns) */
    LOS_Start();

    while (1) { /* should not reach here */ }
}

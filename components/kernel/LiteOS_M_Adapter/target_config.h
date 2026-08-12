/**
 * @file   target_config.h
 * @brief  LiteOS-M target configuration for LN882H (Cortex-M4F).
 *
 *         los_config.h does `#include "target_config.h"`; any LOSCFG_* not set
 *         here falls back to los_config.h's own #ifndef defaults. This is a
 *         STARTER config — values marked TODO need verification/tuning during
 *         stage-1 bring-up.
 */
#ifndef _TARGET_CONFIG_H
#define _TARGET_CONFIG_H

/* Pull in the LN882H CMSIS device header (includes core_cm4.h and defines the
 * IRQn_Type / SysTick_IRQn / SysTick / SCB symbols that the LiteOS cortex-m4
 * arch sources use). los_config.h #includes this file, so every LOS TU gets it. */
#include "ln882h.h"

/* ln882h.h's IRQn enum omits these CMSIS core-exception numbers that the LiteOS
 * cortex-m4 arch (los_interrupt.c hwiForm setup) references. Provide them. */
#ifndef NonMaskableInt_IRQn
#define NonMaskableInt_IRQn    (-14)
#endif
#ifndef MemoryManagement_IRQn
#define MemoryManagement_IRQn  (-12)
#endif
#ifndef BusFault_IRQn
#define BusFault_IRQn          (-11)
#endif
#ifndef UsageFault_IRQn
#define UsageFault_IRQn        (-10)
#endif

/* =============================================================================
 *  Architecture: Cortex-M4F
 *  The GCC arch port lives at kernel_liteos_m/arch/arm/cortex-m4/gcc/.
 *  LOSCFG_ARCH_FPU_ENABLE gates saving/restoring S0-S31 + FPSCR on context
 *  switch (mandatory for -mfpu=fpv4-sp-d16 -mfloat-abi=hard builds).
 * ============================================================================= */
#define LOSCFG_ARCH_CORTEX_M4
#define LOSCFG_ARCH_FPU_ENABLE

/* =============================================================================
 *  Interrupt vector table — keep the app's STATIC __Vectors (startup_ln882h_gcc.c).
 *  With the LOS default (1), HalHwiInit builds its own RAM table `hwiForm`, fills
 *  EVERY external-IRQ slot with HalHwiDefaultHandler, and relocates SCB->VTOR to it
 *  — wiping out the wifi handlers (MAC_Handler / TIMER3 / UART) wired in __Vectors.
 *  Set 0 so the wifi stack's static vector table stays in effect. That table already
 *  routes the LOS core exceptions (PendSV->HalPendSV, SVC->HalExcSvcCall,
 *  SysTick->SysTick_Handler, faults->HalExc*) verified in stage-1, plus the wifi
 *  external ISRs. LOS still sets NVIC priority grouping + enables usage/bus/mem faults.
 * ============================================================================= */
#define LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT   0

/* =============================================================================
 *  System clock & tick
 *  TODO: confirm LN882H actual HCLK (used to program SysTick reload).
 *        160MHz is a placeholder — verify in mcu/ln882h clock config.
 *  Tick = 1000Hz to match the original FreeRTOS baseline (1ms).
 * ============================================================================= */
#define OS_SYS_CLOCK                       (160000000UL)  /* TODO: verify */
#define LOSCFG_BASE_CORE_TICK_PER_SECOND   (1000UL)
/* SysTick is a 24-bit down-counter; max reload value (required by los_sched.c). */
#define LOSCFG_BASE_CORE_TICK_RESPONSE_MAX (0xFFFFFFUL)

/* =============================================================================
 *  Task scheduler
 *  Priority 0 = highest, 31 = lowest (matches OS_TASK_PRIORITY_LOWEST=31).
 * ============================================================================= */
#define LOSCFG_BASE_CORE_TSK_PRIOR         32
#define LOSCFG_BASE_CORE_TSK_LIMIT         32        /* max tasks — wifi+lwip+app need headroom (was 15) */
#define LOSCFG_BASE_CORE_TSK_DEFAULT_STACK_SIZE (0x1000)  /* 4 KiB */
#define LOSCFG_BASE_CORE_TSK_IDLE_STACK_SIZE    (0x180)
#define LOSCFG_BASE_CORE_TSK_SWTMR_STACK_SIZE   (LOSCFG_BASE_CORE_TSK_DEFAULT_STACK_SIZE)
#define LOSCFG_BASE_CORE_TSK_MIN_STACK_SIZE     (0x130)

/* =============================================================================
 *  Software timers (used by OS_Timer / LOS_Swtmr)
 * ============================================================================= */
#define LOSCFG_BASE_CORE_SWTMR              1
#define LOSCFG_BASE_CORE_SWTMR_TASK_PRIO    0
/* THE real pool-size macro is LOSCFG_BASE_CORE_SWTMR_LIMIT (defaults to only 5!).
 * LOSCFG_OS_SWTMR_MAX_ROOMS is NOT used by the kernel. The wifi stack creates many
 * protocol-timeout timers; 5 -> "[WLIB_E]Create timer failed". */
#define LOSCFG_BASE_CORE_SWTMR_LIMIT        48

/* =============================================================================
 *  IPC pools (semaphore / mutex / queue counts)
 *  TODO: tune to actual app usage after stage-2 bring-up.
 * ============================================================================= */
#define LOSCFG_BASE_IPC_SEM_LIMIT           64
#define LOSCFG_BASE_IPC_MUX_LIMIT           48
#define LOSCFG_BASE_IPC_QUEUE_LIMIT         48

/* =============================================================================
 *  System heap — EXTERNAL mode.
 *  Point LiteOS's system pool at the LN SDK heap0 region (heap0_start..heap0_end,
 *  provided by ln882h.ld) — exactly what FreeRTOS heap_5 used. This eliminates the
 *  96 KiB static g_memStart[] array (LOSCFG_SYS_EXTERNAL_HEAP gates it out in
 *  los_memory.c), so bss matches the FreeRTOS footprint (~126 KiB) and the wifi
 *  RF-cal scratch region (fixed 0x20020000) stays clear of bss. One pool serves
 *  both the kernel (task stacks, CBs) and the OSAL OS_Malloc path.
 * ============================================================================= */
#define LOSCFG_SYS_EXTERNAL_HEAP           1
extern void *heap0_start;
extern void *heap0_len;   /* ln882h.ld: PROVIDE(heap0_len = heap0_end - heap0_start); the symbol's ADDRESS == the length */
#define LOSCFG_SYS_HEAP_ADDR               ((void *)&heap0_start)
#define LOSCFG_SYS_HEAP_SIZE               ((uint32_t)&heap0_len)

#endif /* _TARGET_CONFIG_H */

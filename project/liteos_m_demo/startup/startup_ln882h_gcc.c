/**
 * @file   startup_ln882h_gcc.c
 * @brief  LN882H GCC startup with the core exception vectors routed to LiteOS-M.
 *         Derived from project/wifi_mcu_basic_example/startup/startup_ln882h_gcc.c;
 *         only the system-exception entries differ (PendSV/SVC/SysTick/HardFault...).
 *
 *         HalPendSV is a pure-asm context switch in los_dispatch.S and MUST be the
 *         direct vector entry (never wrapped/called from C, or the stack frame is
 *         wrong). SysTick_Handler is provided (weak) by los_interrupt.c, so we keep
 *         the name in the table and let the linker resolve it there.
 */
#include "ln882h.h"
#include "ln_compiler.h"

/*----------------------------------------------------------------------------
  Linker generated Symbols
 *----------------------------------------------------------------------------*/
extern uint32_t __copysection_ram0_load;
extern uint32_t __copysection_ram0_start;
extern uint32_t __copysection_ram0_end;
extern uint32_t __etext;
extern uint32_t __bss_ram0_start__;
extern uint32_t __bss_ram0_end__;
extern uint32_t __StackTop;
extern uint32_t __retention_start__;
extern uint32_t __retention_end__;

typedef void (*pFunc)(void);
extern int main(int argc, char *argv[]);

/*----------------------------------------------------------------------------
  LiteOS-M core exception handlers (defined in los_exc.S / los_dispatch.S /
  los_interrupt.c). Routed directly from the vector table below.
 *----------------------------------------------------------------------------*/
extern void HalExcNMI(void);
extern void HalExcHardFault(void);
extern void HalExcMemFault(void);
extern void HalExcBusFault(void);
extern void HalExcUsageFault(void);
extern void HalExcSvcCall(void);
extern void HalPendSV(void);
/* SysTick_Handler is provided (weak) by los_interrupt.c — referenced by name. */
extern void SysTick_Handler(void);

void Reset_Handler(void);   /* forward decl (referenced by the vector table) */

/*----------------------------------------------------------------------------
  Device IRQ handlers (not yet wired; default to spin). Provided weak here.
 *----------------------------------------------------------------------------*/
__WEAK__ void DebugMon_Handler(void) { while (1); }
__WEAK__ void WDT_IRQHandler(void)        { while (1); }
__WEAK__ void EXT_IRQHandler(void)        { while (1); }
__WEAK__ void RTC_IRQHandler(void)        { while (1); }
__WEAK__ void RFSLP_IRQHandler(void)      { while (1); }
__WEAK__ void MAC_IRQHandler(void)        { while (1); }
__WEAK__ void BLE_WAKE_IRQHandler(void)   { while (1); }
__WEAK__ void BLE_ERR_IRQHandler(void)    { while (1); }
__WEAK__ void BLE_MAC_IRQHandler(void)    { while (1); }
__WEAK__ void DMA_IRQHandler(void)        { while (1); }
__WEAK__ void QSPI_IRQHandler(void)       { while (1); }
__WEAK__ void SDIO_F1_IRQHandler(void)    { while (1); }
__WEAK__ void SDIO_F2_IRQHandler(void)    { while (1); }
__WEAK__ void SDIO_F3_IRQHandler(void)    { while (1); }
__WEAK__ void CM4_FPIXC_IRQHandler(void)  { while (1); }
__WEAK__ void CM4_FPOFC_IRQHandler(void)  { while (1); }
__WEAK__ void CM4_FPUFC_IRQHandler(void)  { while (1); }
__WEAK__ void CM4_FPIOC_IRQHandler(void)  { while (1); }
__WEAK__ void CM4_FPDZC_IRQHandler(void)  { while (1); }
__WEAK__ void CM4_FPIDC_IRQHandler(void)  { while (1); }
__WEAK__ void I2C_IRQHandler(void)        { while (1); }
__WEAK__ void SPI0_IRQHandler(void)       { while (1); }
__WEAK__ void SPI1_IRQHandler(void)       { while (1); }
__WEAK__ void UART0_IRQHandler(void)      { while (1); }
__WEAK__ void UART1_IRQHandler(void)      { while (1); }
__WEAK__ void UART2_IRQHandler(void)      { while (1); }
__WEAK__ void ADC_IRQHandler(void)        { while (1); }
__WEAK__ void WS_IRQHandler(void)         { while (1); }
__WEAK__ void I2S_IRQHandler(void)        { while (1); }
__WEAK__ void GPIOA_IRQHandler(void)      { while (1); }
__WEAK__ void GPIOB_IRQHandler(void)      { while (1); }
__WEAK__ void TIMER0_IRQHandler(void)     { while (1); }
__WEAK__ void TIMER1_IRQHandler(void)     { while (1); }
__WEAK__ void TIMER2_IRQHandler(void)     { while (1); }
__WEAK__ void TIMER3_IRQHandler(void)     { while (1); }
__WEAK__ void ADV_TIMER_IRQHandler(void)  { while (1); }
__WEAK__ void AES_IRQHandler(void)        { while (1); }
__WEAK__ void TRNG_IRQHandler(void)       { while (1); }
__WEAK__ void PAOTD_IRQHandler(void)      { while (1); }

/*----------------------------------------------------------------------------
  Stack
 *----------------------------------------------------------------------------*/
#define __STACK_SIZE 0x00000600
static uint8_t stack[__STACK_SIZE] __attribute__((aligned(8), used, section(".stack")));

/*----------------------------------------------------------------------------
  Exception / Interrupt Vector table  (core exceptions -> LiteOS-M)
 *----------------------------------------------------------------------------*/
extern const pFunc __Vectors[240];
const pFunc __Vectors[240] __attribute__((section(".vectors"))) = {
    (pFunc)(&__StackTop),        /* (0x00) Initial Stack Pointer            */
    Reset_Handler,               /* (0x04) Reset                            */
    HalExcNMI,                   /* (0x08) NMI          -> LiteOS           */
    HalExcHardFault,             /* (0x0C) HardFault    -> LiteOS           */
    HalExcMemFault,              /* (0x10) MemManage    -> LiteOS           */
    HalExcBusFault,              /* (0x14) BusFault     -> LiteOS           */
    HalExcUsageFault,            /* (0x18) UsageFault   -> LiteOS           */
    0, 0, 0, 0,                  /* reserved                               */
    HalExcSvcCall,               /* (0x2C) SVC          -> LiteOS           */
    DebugMon_Handler,            /* (0x30) Debug Monitor                    */
    0,                           /* reserved                               */
    HalPendSV,                   /* (0x38) PendSV       -> LiteOS ctx switch*/
    SysTick_Handler,             /* (0x3C) SysTick      -> LiteOS (weak)    */

    /* Device interrupts (default spin until wired) */
    WDT_IRQHandler, EXT_IRQHandler, RTC_IRQHandler, RFSLP_IRQHandler,
    MAC_IRQHandler, BLE_WAKE_IRQHandler, BLE_ERR_IRQHandler, BLE_MAC_IRQHandler,
    DMA_IRQHandler, QSPI_IRQHandler, SDIO_F1_IRQHandler, SDIO_F2_IRQHandler,
    SDIO_F3_IRQHandler, CM4_FPIXC_IRQHandler, CM4_FPOFC_IRQHandler, CM4_FPUFC_IRQHandler,
    CM4_FPIOC_IRQHandler, CM4_FPDZC_IRQHandler, CM4_FPIDC_IRQHandler, I2C_IRQHandler,
    SPI0_IRQHandler, SPI1_IRQHandler, UART0_IRQHandler, UART1_IRQHandler,
    UART2_IRQHandler, ADC_IRQHandler, WS_IRQHandler, I2S_IRQHandler,
    GPIOA_IRQHandler, GPIOB_IRQHandler, TIMER0_IRQHandler, TIMER1_IRQHandler,
    TIMER2_IRQHandler, TIMER3_IRQHandler, ADV_TIMER_IRQHandler, AES_IRQHandler,
    TRNG_IRQHandler, PAOTD_IRQHandler,
};

/*----------------------------------------------------------------------------
  Reset Handler
 *----------------------------------------------------------------------------*/
void Reset_Handler(void)
{
    uint32_t *pSrc, *pDest;

    pSrc  = &__copysection_ram0_load;
    pDest = &__copysection_ram0_start;
    for (; pDest < &__copysection_ram0_end; ) {
        *pDest++ = *pSrc++;
    }

    pDest = &__bss_ram0_start__;
    for (; pDest < &__bss_ram0_end__; ) {
        *pDest++ = 0UL;
    }

    pDest = &__retention_start__;
    for (; pDest < &__retention_end__; ) {
        *pDest++ = 0UL;
    }

    SystemInit();        /* CMSIS system init (clocks) */
    main(0, NULL);
}

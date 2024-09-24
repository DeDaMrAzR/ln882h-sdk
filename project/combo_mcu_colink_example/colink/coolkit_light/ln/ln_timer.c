#include "ln_timer.h"
#include "osal/osal.h"

OS_Timer_t g_timer_hd;

int8_t lnTimerCreate(void * cb, uint32_t cycle_period)
{
    if(OS_OK == OS_TimerCreate((OS_Timer_t *)&g_timer_hd, OS_TIMER_ONCE, (OS_TimerCallback_t)cb, NULL, cycle_period))
    {
        return 0;
    }

    return -1;
}

int8_t lnTimerStart(void)
{
    if (OS_OK == OS_TimerStart((OS_Timer_t *)&g_timer_hd))
    {
        return 0;
    }
    
    return -1;
}

int8_t lnTimerStop(void)
{
    OS_TimerStop((OS_Timer_t *)&g_timer_hd);
    OS_TimerDelete(&g_timer_hd);
    return 0;
}

void lnDelayMs(uint32_t ms)
{
    OS_MsDelay(ms);
}


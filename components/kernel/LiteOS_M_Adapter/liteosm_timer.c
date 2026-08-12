/**
 * @file   liteosm_timer.c
 * @brief  LN882H OSAL software-timer implementation on LiteOS-M (LOS native).
 */
#include "./LiteOS_M_Adapter/liteosm_timer.h"

/* Map OS timer type to a LOS swtmr mode.
 *  - ONE-SHOT  -> LOS_SWTMR_MODE_NO_SELFDELETE  (dormant after fire, restartable;
 *                                                matches FreeRTOS one-shot which does
 *                                                NOT auto-delete and persists until delete)
 *  - PERIODIC  -> LOS_SWTMR_MODE_PERIOD
 */
static UINT8 os_timer_mode(OS_TimerType type)
{
    return (type == OS_TIMER_PERIODIC) ? LOS_SWTMR_MODE_PERIOD : LOS_SWTMR_MODE_NO_SELFDELETE;
}

/* LOS swtmr interval unit is documented as ms (los_swtmr.h). VERIFY at stage-1 runtime. */
static OS_Status os_timer_recreate(OS_Timer_t *timer, OS_Time_t periodMS)
{
    if (LOS_SwtmrCreate((UINT32)periodMS, os_timer_mode(timer->type),
                        (SWTMR_PROC_FUNC)timer->cb, &timer->handle,
                        (UINT32)(UINTPTR)timer->arg) != LOS_OK) {
        return OS_FAIL;
    }
    return OS_OK;
}

OS_Status OS_TimerCreate(OS_Timer_t *timer, OS_TimerType type,
                         OS_TimerCallback_t cb, void *arg, OS_Time_t periodMS)
{
    if (timer == NULL || cb == NULL) {
        return OS_E_PARAM;
    }
    timer->cb     = cb;
    timer->arg    = arg;
    timer->type   = type;
    timer->active = 0;
    timer->handle = OS_INVALID_HANDLE;
    return os_timer_recreate(timer, periodMS);
}

OS_Status OS_TimerDelete(OS_Timer_t *timer)
{
    if (timer == NULL || timer->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    timer->active = 0;
    return OS_StatusFromLos(LOS_SwtmrDelete(timer->handle));
}

OS_Status OS_TimerStart(OS_Timer_t *timer)
{
    if (timer == NULL || timer->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    if (LOS_SwtmrStart(timer->handle) != LOS_OK) {
        return OS_FAIL;
    }
    timer->active = 1;
    return OS_OK;
}

OS_Status OS_TimerStop(OS_Timer_t *timer)
{
    if (timer == NULL || timer->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    if (LOS_SwtmrStop(timer->handle) != LOS_OK) {
        return OS_FAIL;
    }
    timer->active = 0;
    return OS_OK;
}

OS_Status OS_TimerChangePeriod(OS_Timer_t *timer, OS_Time_t periodMS)
{
    /* LOS has no in-place period change: stop + delete + recreate, then START.
     * Matches FreeRTOS xTimerChangePeriod semantics: changing the period (re)starts
     * the timer even if it wasn't running. CRITICAL — the wifi stack arms/re-arms
     * its one-shot protocol timers via wlib_os_timer_start -> OS_TimerChangePeriod,
     * so this MUST always start (not only if previously active); otherwise the
     * timeout callback never fires and the protocol stalls (e.g. stuck after PSK). */
    if (timer == NULL || timer->handle == OS_INVALID_HANDLE) {
        return OS_E_PARAM;
    }
    (void)LOS_SwtmrStop(timer->handle);
    (void)LOS_SwtmrDelete(timer->handle);
    timer->handle = OS_INVALID_HANDLE;
    if (os_timer_recreate(timer, periodMS) != OS_OK) {
        return OS_FAIL;
    }
    if (LOS_SwtmrStart(timer->handle) != LOS_OK) {
        return OS_FAIL;
    }
    timer->active = 1;
    return OS_OK;
}

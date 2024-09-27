#include "colink_light_timer.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"

#include "colink_light_control.h"
static OS_Timer_t s_lightTmr;

static void colink_light_tmr_cb(void *arg)
{

}


void colink_light_timer_init(void)
{
    ln_start_tmr(&s_lightTmr, OS_TIMER_PERIODIC, ln_scan_timep_tmr_cb, NULL, 1000);

}



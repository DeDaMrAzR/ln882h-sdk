#include "colink_energy.h"
#include "ln_drv_bl0937.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"

#define COLINK_ENERGY_READ_PERIODIC      (5000)

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_energy_msg_t;


static colink_energy_env_t s_colinkEnergyEnv = {0};


colink_energy_env_t* get_colink_energy_handle(void)
{
    return &s_colinkEnergyEnv;
}

static void colink_energy_tmr_cb(void *arg)
{
    //struct tm *p;
    uint32_t local_timep = s_colinkEnergyEnv.tmr_tick;//get_colink_mcu_handle()->timep;
    colink_energy_msg_t msg;

    //p = localtime(&local_timep);

    msg.id      = COLINK_ENERGY_MSG_UPDATE;
    msg.len     = 0;
    msg.msg     = NULL;

    s_colinkEnergyEnv.tmr_tick++;

    OS_QueueSend(&s_colinkEnergyEnv.queue, &msg, OS_WAIT_FOREVER);

    LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", OS_HeapSizeGet(), OS_GetFreeHeapSize());
}


static void colink_energy_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_energy_msg_t msg;

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&s_colinkEnergyEnv.queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            Log_e("msg id %d", msg.id);
            switch (msg.id)
            {
                case COLINK_ENERGY_MSG_UPDATE:
                {
                    int current;
                    int voltage;
                    uint64_t energy;
                    current = bl0937_getCurrent();
                    voltage = bl0937_getVoltage();
                    energy  = bl0937_getEnergy();
                    s_colinkEnergyEnv.everyday_consum += energy*COLINK_ENERGY_READ_PERIODIC;
                    if(s_colinkEnergyEnv.record_en)
                        s_colinkEnergyEnv.record_consum += energy*COLINK_ENERGY_READ_PERIODIC;
                    else
                        s_colinkEnergyEnv.record_consum = 0;
                    //colink_light_update();
                    Log_e("energy %f,%d,%f", s_colinkEnergyEnv.everyday_consum, s_colinkEnergyEnv.record_en, s_colinkEnergyEnv.record_consum);
                }
                    break;

                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
    }
}

void colink_energy_init(void)
{
    Log_e("colink_energy_init");

    bl0937_timestamp_us_init();
    bl0937_init(COLINK_ENERGY_CF_PIN, COLINK_ENERGY_CF1_PIN, COLINK_ENERGY_SEL_PIN, MODE_VOLTAGE);

    if(OS_OK != OS_ThreadCreate(&s_colinkEnergyEnv.thread, "ColinkEnergy", colink_energy_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 6 * 1024))
    {
        LN_ASSERT(1);
    }

    if(OS_OK != OS_QueueCreate(&s_colinkEnergyEnv.queue, 64, sizeof(colink_energy_msg_t)))
    {
        LN_ASSERT(1);
    }

    if (OS_OK != OS_TimerCreate(&s_colinkEnergyEnv.timer, OS_TIMER_PERIODIC, colink_energy_tmr_cb, NULL, COLINK_ENERGY_READ_PERIODIC))
    {
        Log_e("OS_TimerCreate fail!");
    }

    if (OS_OK != OS_TimerStart(&s_colinkEnergyEnv.timer))
    {
        Log_e("OS_TimerStart fail!");
    }
}


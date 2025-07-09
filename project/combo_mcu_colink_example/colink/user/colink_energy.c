#include "colink_energy.h"
#include "colink_define.h"
#include "colink_mcu_driver_port.h"

#include "ln_drv_bl0937.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"
#include <time.h>

#define COLINK_ENERGY_READ_PERIODIC             (5000)
#define COLINK_ENERGY_FLASH_UPD_PERIODIC        (10*60/(COLINK_ENERGY_READ_PERIODIC/1000))

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_energy_msg_t;

typedef struct {
    int     magic;
    int     history_count;
    float   day_energy;
    float   record_energy;
    float   history_energy[168];
} colink_energy_history_t;

enum {
    COLINK_FLASH_UPD_NULL = 0,
    COLINK_STORE_UPD_RECORD,
    COLINK_STORE_UPD_HISTORY,
};

enum {
    COLINK_HISTORY_UPD_IDLE = 0,
    COLINK_HISTORY_UPD_WAIT,
    COLINK_HISTORY_UPD_FINISH,
};


static colink_energy_env_t s_colinkEnergyEnv = {0};
static colink_energy_history_t s_energy_cache = {0};
static int flash_energy_sector_index = 0;

#define FLASH_ENERGY_DATA_LEN       (sizeof(colink_energy_history_t))
#define FLASH_MAGIC_LAST            (0xA5A4)    //上一个存数据的扇区
#define FLASH_MAGIC_NOW             (0xA5A5)    //当前存数据的扇区


colink_energy_env_t* get_colink_energy_handle(void)
{
    return &s_colinkEnergyEnv;
}

static int8_t colink_energy_load_record(void)
{
    uint32_t offset = 0;

    for(int i = 0;i< LIIGHT_ENERGY_SECT_NUM; i++)
    {
        memset(&s_energy_cache, 0, FLASH_ENERGY_DATA_LEN);
        offset = LIIGHT_ENERGY_FLASH_SECT1 + i*LIGHT_SECTOR_SIZE_4KB;
#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
        hal_flash_read_by_cache(offset, FLASH_ENERGY_DATA_LEN, &s_energy_cache);
#else
        hal_flash_read(offset, FLASH_ENERGY_DATA_LEN, s_energy_cache);
#endif

        if(FLASH_MAGIC_NOW == s_energy_cache.magic) {
            flash_energy_sector_index = i;
            break;
        }
    }

    return 0;
}

static uint8_t colink_check_store(void)
{
    uint8_t type = COLINK_FLASH_UPD_NULL;

    //强制更新一次
    if(s_colinkEnergyEnv.flash_force_upd_flag) {
        s_colinkEnergyEnv.flash_force_upd_flag = 0;
        type = COLINK_STORE_UPD_RECORD;
        return type;
    }

    if(COLINK_HISTORY_UPD_WAIT == s_colinkEnergyEnv.flash_history_upd_state) {
        s_colinkEnergyEnv.flash_upd_tmr = 0;
        type = COLINK_STORE_UPD_HISTORY;
        s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_FINISH;
    } else if(s_colinkEnergyEnv.flash_upd_tmr >= COLINK_ENERGY_FLASH_UPD_PERIODIC) {
        s_colinkEnergyEnv.flash_upd_tmr = 0;
        type = COLINK_STORE_UPD_RECORD;
    }

    return type;
}

static int8_t colink_energy_store_record(void)
{
    uint32_t offset = 0;
    uint8_t store_type = colink_check_store();

    //不需要存储，直接退出
    if(!store_type)
        return 0;

    s_energy_cache.day_energy           = s_colinkEnergyEnv.day_consum;
    s_energy_cache.history_energy[0]    = s_colinkEnergyEnv.day_consum / (60*60);
    s_energy_cache.record_energy        = s_colinkEnergyEnv.record_consum;
    offset = LIIGHT_ENERGY_FLASH_SECT1 + flash_energy_sector_index*LIGHT_SECTOR_SIZE_4KB;

    if(COLINK_STORE_UPD_RECORD == store_type)
    {
        //每10分钟更新一次用电量到flash
        s_energy_cache.magic            = FLASH_MAGIC_NOW;

        hal_flash_erase(offset, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);
    }
    else if(COLINK_STORE_UPD_HISTORY == store_type)
    {
        //将当前扇区设置为旧扇区
        s_energy_cache.magic            = FLASH_MAGIC_LAST;
        hal_flash_erase(offset, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);

        //每天更换一次扇区，将数据写入到新扇区
        flash_energy_sector_index = (flash_energy_sector_index + 1) % 4;
        offset = LIIGHT_ENERGY_FLASH_SECT1 + flash_energy_sector_index*LIGHT_SECTOR_SIZE_4KB;
        //将今天的数据放到数组最前面
        for(int i=1;i<(COLINK_ENERGY_HOSTORY_H186DAYS);i++)
            s_energy_cache.history_energy[COLINK_ENERGY_HOSTORY_H186DAYS-i] = s_energy_cache.history_energy[COLINK_ENERGY_HOSTORY_H186DAYS-i-1];
        s_energy_cache.history_energy[0] = 0;
        s_energy_cache.day_energy = 0;
        if(s_energy_cache.history_count < COLINK_ENERGY_HOSTORY_H186DAYS)
            s_energy_cache.history_count ++;

        s_energy_cache.magic            = FLASH_MAGIC_NOW;
        hal_flash_erase(offset, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);
    }

    return 0;
}

static void colink_energy_tmr_cb(void *arg)
{
    struct tm *p;
    uint32_t local_timep = s_colinkEnergyEnv.tmr_tick;//get_colink_mcu_handle()->timep;
    uint32_t net_timep = get_colink_mcu_handle()->timep;
    colink_energy_msg_t msg;

    s_colinkEnergyEnv.tmr_tick++;
    s_colinkEnergyEnv.flash_upd_tmr++;

    if(net_timep) //联网时，每天凌晨更新历史电量
    {
        p = localtime(&net_timep);

        if(!p->tm_hour && !p->tm_min && !s_colinkEnergyEnv.flash_history_upd_state)
        {
            s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_WAIT;
        }
        else
        {
            if(COLINK_HISTORY_UPD_FINISH == s_colinkEnergyEnv.flash_history_upd_state)
                s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_IDLE;
        }
    }
    else //未联网时，每24小时更新历史电量
    {
        if(0 == (local_timep*COLINK_ENERGY_READ_PERIODIC/1000) %(24*60*60))
            s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_WAIT;

        if(COLINK_HISTORY_UPD_FINISH == s_colinkEnergyEnv.flash_history_upd_state)
            s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_IDLE;
    }

    msg.id      = COLINK_ENERGY_MSG_UPDATE;
    msg.len     = 0;
    msg.msg     = NULL;
    OS_QueueSend(&s_colinkEnergyEnv.queue, &msg, OS_WAIT_FOREVER);

    //LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", OS_HeapSizeGet(), OS_GetFreeHeapSize());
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
                    s_colinkEnergyEnv.day_consum += energy*COLINK_ENERGY_READ_PERIODIC;
                    if(s_colinkEnergyEnv.record_en)
                        s_colinkEnergyEnv.record_consum += energy*COLINK_ENERGY_READ_PERIODIC;
                    else
                        s_colinkEnergyEnv.record_consum = 0;

                    colink_energy_store_record();
                    Log_e("energy %f,%d,%f", s_colinkEnergyEnv.day_consum, s_colinkEnergyEnv.record_en, s_colinkEnergyEnv.record_consum);
                }
                    break;
                case COLINK_ENERGY_MSG_STORE_DAYKWH:
                    break;

                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
    }
}

int colink_get_history_Kwh(uint8_t type, char**data)
{
    char *history = NULL;
    int day_num = type;

    if(COLINK_ENERGY_HOSTORY_H100DAYS != type && COLINK_ENERGY_HOSTORY_H186DAYS != type)
        return -1;

    history = OS_Malloc(day_num*6 +1);

    if(history) {
        for(int i=0;i<type;i++) {
            int kwh = (int)(s_energy_cache.history_energy[i] * 100);
            char day_kwh_str[6];
            sprintf(day_kwh_str, "%02x%02d%02d", kwh/100, (kwh%100)/10, (kwh%10));
            memcpy(history+i*6, day_kwh_str, 6);
        }
        history[day_num*6] = '\0';
    }
    Log_i("history %s\r\n", history);
    *data = history;

    return 0;
}

void colink_energy_init(void)
{
    Log_e("colink_energy_init");

    memcpy(&s_energy_cache, 0, FLASH_ENERGY_DATA_LEN);
    colink_energy_load_record();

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

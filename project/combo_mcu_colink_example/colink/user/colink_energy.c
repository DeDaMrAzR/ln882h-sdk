#include "colink_energy.h"
#include "colink_define.h"
#include "colink_mcu_driver_port.h"
#include "colink_plug_control.h"
#include "colink_lan.h"
#include "colink_json_parse.h"
#include "colink_network.h"
#include "colink_profile.h"
#include "colink_user_config.h"

#include "ln_drv_bl0937.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv_api.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"
#include <time.h>

#define COLINK_ENERGY_READ_PERIODIC             (3000)
#define COLINK_ENERGY_FLASH_UPD_PERIODIC        (30*60/(COLINK_ENERGY_READ_PERIODIC/1000))

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_energy_msg_t;

typedef struct {
    int         magic;
    int         history_count;
    int         record_en;
    //uint32_t    loc_timep;
    uint32_t    net_timep;
    uint32_t    day_work_time;
    float       day_energy;//单位kWh
    float       record_energy;//单位kWh
    float       history_energy[COLINK_ENERGY_HOSTORY_H186DAYS];//单位Kwh
} colink_energy_history_t;

enum {
    COLINK_FLASH_UPD_NULL = 0,
    COLINK_FLASH_UPD_RECORD,
    COLINK_FLASH_UPD_HISTORY,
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

static colink_energy_alarm_t s_default_alarm = {
    0,
    {-1, -1 },
    {-1, -1 },
    {-1, -1 },
};

colink_energy_env_t* get_colink_energy_handle(void)
{
    return &s_colinkEnergyEnv;
}

static int8_t colink_energy_load_record(void)
{
    uint32_t offset = 0;
    bool has_data = false;

    for(int i = 0;i< LIIGHT_ENERGY_SECT_NUM; i++)
    {
        //memset(&s_energy_cache, 0, FLASH_ENERGY_DATA_LEN);memset(&s_energy_cache, 0, FLASH_ENERGY_DATA_LEN);
        offset = LIIGHT_ENERGY_FLASH_SECT1 + i*LIGHT_SECTOR_SIZE_4KB;
#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
        hal_flash_read_by_cache(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);
#else
        hal_flash_read(offset, FLASH_ENERGY_DATA_LEN, s_energy_cache);
#endif

        if(FLASH_MAGIC_NOW == s_energy_cache.magic) {
            flash_energy_sector_index = i;
            has_data = true;
            Log_i("sector find ,idx %d", flash_energy_sector_index);
            break;
        }
    }
    if(!has_data) {
        memset(&s_energy_cache, 0, FLASH_ENERGY_DATA_LEN);
    } else {
        s_colinkEnergyEnv.day_work_time     = s_energy_cache.day_work_time;
        s_colinkEnergyEnv.day_energy        = s_energy_cache.day_energy;
        s_colinkEnergyEnv.record_energy     = s_energy_cache.record_energy;
        s_colinkEnergyEnv.record_en         = s_energy_cache.record_en;
        //s_colinkEnergyEnv.record_start_time = s_energy_cache.record_energy;
    }
    return 0;
}

static uint8_t colink_check_store(void)
{
    uint8_t type = COLINK_FLASH_UPD_NULL;

    //强制更新一次
    if(s_colinkEnergyEnv.flash_force_upd_flag) {
        s_colinkEnergyEnv.flash_force_upd_flag = 0;
        type = COLINK_FLASH_UPD_RECORD;
        return type;
    }

    if(COLINK_HISTORY_UPD_WAIT == s_colinkEnergyEnv.flash_history_upd_state) {
        s_colinkEnergyEnv.flash_upd_tmr = 0;
        type = COLINK_FLASH_UPD_HISTORY;
        s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_FINISH;
    } else if(s_colinkEnergyEnv.flash_upd_tmr >= COLINK_ENERGY_FLASH_UPD_PERIODIC) {
        s_colinkEnergyEnv.flash_upd_tmr = 0;
        type = COLINK_FLASH_UPD_RECORD;
    }

    return type;
}

static void colink_energy_reset_today(void)
{
    s_energy_cache.history_energy[0] = 0;
    s_energy_cache.day_energy = 0;
    s_energy_cache.day_work_time = 0;

    s_colinkEnergyEnv.day_energy = 0;
    s_colinkEnergyEnv.day_work_time = 0;
    s_colinkEnergyEnv.accrue_power   = 0;
    bl0937_resetEnergy(0);
}

static int8_t colink_energy_store_record(void)
{
    uint32_t offset = 0;
    uint8_t store_type = colink_check_store();

    Log_i("store_type %d, sector idx %d", store_type, flash_energy_sector_index);

    //不需要存储，直接退出
    if(!store_type)
        return -1;

    s_energy_cache.day_energy           = s_colinkEnergyEnv.day_energy;
    s_energy_cache.history_energy[0]    = s_colinkEnergyEnv.day_energy;
    s_energy_cache.record_energy        = s_colinkEnergyEnv.record_energy;
    s_energy_cache.record_en            = s_colinkEnergyEnv.record_en;
    s_energy_cache.day_work_time        = s_colinkEnergyEnv.day_work_time;

    //记录时间，掉电或者是断网时，根据这个更新每日电量历史记录
    s_energy_cache.net_timep = get_colink_mcu_handle()->get_timep();

    offset = LIIGHT_ENERGY_FLASH_SECT1 + flash_energy_sector_index*LIGHT_SECTOR_SIZE_4KB;

    if(COLINK_FLASH_UPD_RECORD == store_type)
    {
        //每10分钟更新一次用电量到flash
        s_energy_cache.magic            = FLASH_MAGIC_NOW;

        hal_flash_erase(offset, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);
    }
    else if(COLINK_FLASH_UPD_HISTORY == store_type)
    {
        //将当前扇区设置为旧扇区,不擦除旧扇区是为了可以从旧扇区恢复数据
        s_energy_cache.magic            = FLASH_MAGIC_LAST;
        hal_flash_erase(offset, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);

        //每天更换一次扇区，将数据写入到新扇区
        flash_energy_sector_index = (flash_energy_sector_index + 1) % 4;
        offset = LIIGHT_ENERGY_FLASH_SECT1 + flash_energy_sector_index*LIGHT_SECTOR_SIZE_4KB;
        //将今天的历史数据放到数组最前面
        for(int i=1;i<COLINK_ENERGY_HOSTORY_H186DAYS;i++)
            s_energy_cache.history_energy[COLINK_ENERGY_HOSTORY_H186DAYS-i] = s_energy_cache.history_energy[COLINK_ENERGY_HOSTORY_H186DAYS-i-1];
        if(s_energy_cache.history_count < COLINK_ENERGY_HOSTORY_H186DAYS)
            s_energy_cache.history_count ++;

        colink_energy_reset_today();

        Log_i("sector idx %d, history num %d", flash_energy_sector_index, s_energy_cache.history_count);

        s_energy_cache.magic = FLASH_MAGIC_NOW;
        hal_flash_erase(offset, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);
    }

    Log_i("energy flash update success");

    return 0;
}

static int8_t colink_energy_history_record_upd(void)
{
    uint32_t day_offset = 0;
    uint32_t addr_offset = 0;
    uint32_t utc_timep = get_colink_mcu_handle()->get_timep();

    Log_i("sector idx %d",flash_energy_sector_index);

    if(!utc_timep || utc_timep < s_energy_cache.net_timep)
        return -1;

    //计算这次联网与上次记录的天数间隔，将历史记录往后偏移
    if(s_energy_cache.net_timep)
        day_offset = (utc_timep - s_energy_cache.net_timep)/(60*60*24);

    if(!day_offset)
        return -1;

    if(day_offset > COLINK_ENERGY_HOSTORY_H186DAYS)
        day_offset = COLINK_ENERGY_HOSTORY_H186DAYS;

    addr_offset = LIIGHT_ENERGY_FLASH_SECT1 + flash_energy_sector_index*LIGHT_SECTOR_SIZE_4KB;

    //历史记录偏移，向后偏移断电断网的天数
    for(int i=day_offset;i<COLINK_ENERGY_HOSTORY_H186DAYS;i++)
        s_energy_cache.history_energy[COLINK_ENERGY_HOSTORY_H186DAYS-i] = s_energy_cache.history_energy[COLINK_ENERGY_HOSTORY_H186DAYS-i-1];
    memset(s_energy_cache.history_energy, 0, sizeof(float)*day_offset);
    //s_energy_cache.history_energy[0]    = s_colinkEnergyEnv.day_energy;

    s_energy_cache.net_timep = get_colink_mcu_handle()->get_timep();
    s_energy_cache.history_count += day_offset;
    if(s_energy_cache.history_count > COLINK_ENERGY_HOSTORY_H186DAYS)
        s_energy_cache.history_count = COLINK_ENERGY_HOSTORY_H186DAYS;

    colink_energy_reset_today();

    Log_i("sector idx %d, history num %d", flash_energy_sector_index, s_energy_cache.history_count);

    s_energy_cache.magic            = FLASH_MAGIC_NOW;
    hal_flash_erase(addr_offset, LIGHT_SECTOR_SIZE_4KB);
    hal_flash_program(addr_offset, FLASH_ENERGY_DATA_LEN, (uint8_t *)&s_energy_cache);

    Log_i("energy flash update success");

    return 0;
}

int colink_energy_history_reset(void)
{
    memset(&s_energy_cache, 0, sizeof(s_energy_cache));
    hal_flash_erase(LIIGHT_ENERGY_FLASH_SECT1, LIGHT_SECTOR_SIZE_4KB*LIIGHT_ENERGY_SECT_NUM);

    Log_i("energy flash earse success");

    return 0;
}

static int colink_energy_check_alarm(float pv, float cv, float vv)
{
    uint16_t type = 0;
    static uint16_t min_trigger_count = 0;

    if(!colink_plug_get_info()->plug_has_open()) {
        min_trigger_count = 0;
        return 0;
    }
    LOG(LOG_LVL_INFO, "type,p,v,c=%0x,%f,%f,%f\r\n",s_colinkEnergyEnv.alarm.alarm_type,pv,vv,cv);

    if((s_colinkEnergyEnv.alarm.alarm_type & COLINK_ENERGY_ALARM_PV_MIN && s_colinkEnergyEnv.alarm.alarm_pv[0] > pv)
                || (s_colinkEnergyEnv.alarm.alarm_type & COLINK_ENERGY_ALARM_VV_MIN && s_colinkEnergyEnv.alarm.alarm_vv[0] > vv)
                || (s_colinkEnergyEnv.alarm.alarm_type & COLINK_ENERGY_ALARM_CV_MIN && s_colinkEnergyEnv.alarm.alarm_cv[0] > cv)) {
        //type = COLINK_PLUG_TRIGGER_ALARM_THD_L;
        min_trigger_count++;
        LOG(LOG_LVL_INFO, "colink_energy_check_alarm min\r\n");
    } else {
        min_trigger_count = 0;
    }
    if(min_trigger_count > 2) {
        min_trigger_count = 0;
        type = COLINK_PLUG_TRIGGER_ALARM_THD_L;
    }

    if((s_colinkEnergyEnv.alarm.alarm_type & COLINK_ENERGY_ALARM_PV_MAX && s_colinkEnergyEnv.alarm.alarm_pv[1] < pv)
                || (s_colinkEnergyEnv.alarm.alarm_type & COLINK_ENERGY_ALARM_VV_MAX && s_colinkEnergyEnv.alarm.alarm_vv[1] < vv)
                || (s_colinkEnergyEnv.alarm.alarm_type & COLINK_ENERGY_ALARM_CV_MAX && s_colinkEnergyEnv.alarm.alarm_cv[1] < cv)) {
        type = COLINK_PLUG_TRIGGER_ALARM_THD_H;
        LOG(LOG_LVL_INFO, "colink_energy_check_alarm max\r\n");
    }

    if(type) {
        colink_plug_msg_send(COLINK_PLUG_MSG_ALARM, &type, sizeof(type));
        LOG(LOG_LVL_INFO, "colink_energy_check_alarm type=%d\r\n", type);
    }

    /*if(type) {
        if(!s_colinkEnergyEnv.alarm_trigger) {
            s_colinkEnergyEnv.alarm_trigger = type;
            colink_plug_msg_send(COLINK_PLUG_MSG_ALARM, &type, sizeof(type));
        }
    } else {
        s_colinkEnergyEnv.alarm_trigger = 0;
    }*/

    return type;
}

static int colink_energy_status_update(float pv, float vv, float cv, uint64_t ev)
{
    bool status_change = false;
    float delta = 0;
    float delta_power = 0;

    if(pv <= 2.5f)
        pv = 0;
    //校验功率变化，大于1W需要上报
    if(s_colinkEnergyEnv.info.p_val >= pv)
        delta = s_colinkEnergyEnv.info.p_val - pv;
    else
        delta = pv - s_colinkEnergyEnv.info.p_val;
    //原功率低于10w，变化量超过1w即上报；原功率大于10w，变化量超过3w才上报；
    if((s_colinkEnergyEnv.info.p_val < 10 && delta >= 1)
                || (s_colinkEnergyEnv.info.p_val >= 10 && delta >= 3)) {
        status_change = true;
        s_colinkEnergyEnv.info.p_val = pv;
    }
    //功率大于等于1w才被认为是有效工作
    if(pv >= 2.5f)
        s_colinkEnergyEnv.day_work_time += COLINK_ENERGY_READ_PERIODIC/1000;

    //校验电压变化，大于5V需要上报
    if(s_colinkEnergyEnv.info.v_val >= vv)
        delta = s_colinkEnergyEnv.info.v_val - vv;
    else
        delta = vv - s_colinkEnergyEnv.info.v_val;
    if(delta >= 5) {//5000 mV
        status_change = true;
        s_colinkEnergyEnv.info.v_val = vv;
    }

    //校验电流变化，大于0.03A需要上报
    if(s_colinkEnergyEnv.info.c_val >= cv)
        delta = s_colinkEnergyEnv.info.c_val - cv;
    else
        delta = cv - s_colinkEnergyEnv.info.c_val;
    if(delta >= 0.03f || (0 == s_colinkEnergyEnv.info.c_val && cv > 0.01f)) { //30 mA
        status_change = true;
        s_colinkEnergyEnv.info.c_val = cv;
        if(s_colinkEnergyEnv.info.c_val < 0.01)
            s_colinkEnergyEnv.info.c_val = 0;
    }

    //校验电量变化，大于0.01kWh需要上报
    delta_power =  (float)((ev - s_colinkEnergyEnv.accrue_power) / 1000.0f);
    if(delta_power >= 0.01f) {
        s_colinkEnergyEnv.accrue_power = ev;
        s_colinkEnergyEnv.day_energy += delta_power;
        if(s_colinkEnergyEnv.record_en)
            s_colinkEnergyEnv.record_energy += delta_power;
        status_change  = true;
    }

    if(s_colinkEnergyEnv.ui_active_change) {
        s_colinkEnergyEnv.ui_active_change = 0;
        status_change  = true;
    }

    LOG(LOG_LVL_INFO, "detla energy=%f\r\n", delta_power);
    LOG(LOG_LVL_INFO, "day_work_time=%d,day_consum=%.2f\r\n", s_colinkEnergyEnv.day_work_time, s_colinkEnergyEnv.day_energy);
    LOG(LOG_LVL_INFO, "record_en=%d,record_energy=%.2f\r\n", s_colinkEnergyEnv.record_en, s_colinkEnergyEnv.record_energy);
    LOG(LOG_LVL_INFO, "p=%.2fW,v=%.2fV,c=%.2fA\r\n", s_colinkEnergyEnv.info.p_val, s_colinkEnergyEnv.info.v_val, s_colinkEnergyEnv.info.c_val);

    return status_change;
}

static void colink_energy_tmr_cb(void *arg)
{
    struct tm *p;
    uint32_t utc_timep = get_colink_mcu_handle()->get_timep();

    s_colinkEnergyEnv.tmr_tick++;
    s_colinkEnergyEnv.flash_upd_tmr++;

    if(utc_timep) //联网时，每天凌晨更新历史电量
    {
        uint32_t loc_timep = utc_timep;
        p = localtime(&loc_timep);
        Log_i("energy_tmr_cb: %d-%d-%d/%d:%d:%d",p->tm_year,p->tm_mon,p->tm_mday,p->tm_hour,p->tm_min,p->tm_sec);

        //首次获取时间戳之后，校准历史记录，防止中间断电很长时间，历史记录错误
        if(!s_colinkEnergyEnv.flash_history_check) {
            s_colinkEnergyEnv.flash_history_check = 1;
            colink_energy_msg_send(COLINK_ENERGY_MSG_HISTORY_CHECK_UPD, NULL, 0);
        }

        // 零点 零分，保存一次历史电量
        if(!p->tm_hour && !p->tm_min)
        {
            if(!s_colinkEnergyEnv.flash_history_upd_state) {
                s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_WAIT;
            }
        }
        else
        {
            if(COLINK_HISTORY_UPD_FINISH == s_colinkEnergyEnv.flash_history_upd_state)
                s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_IDLE;
        }

        Log_i("energy_tmr_cb: %d-%d-%d",utc_timep, s_colinkEnergyEnv.ui_active, s_colinkEnergyEnv.ui_active_start);

        //联网之后初始化一次值
        if(!s_colinkEnergyEnv.ui_active && !s_colinkEnergyEnv.ui_active_start) {
            s_colinkEnergyEnv.ui_active = 65;
            s_colinkEnergyEnv.ui_active_start = utc_timep;
        }

        if(s_colinkEnergyEnv.ui_active \
                    && utc_timep-s_colinkEnergyEnv.ui_active_start > s_colinkEnergyEnv.ui_active)
            s_colinkEnergyEnv.ui_active = 0;
    }
    else //未联网时，每24小时更新历史电量
    {
        uint32_t local_timep = s_colinkEnergyEnv.tmr_tick;
        if(0 == (local_timep*COLINK_ENERGY_READ_PERIODIC/1000) %(24*60*60))
            s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_WAIT;

        if(COLINK_HISTORY_UPD_FINISH == s_colinkEnergyEnv.flash_history_upd_state)
            s_colinkEnergyEnv.flash_history_upd_state = COLINK_HISTORY_UPD_IDLE;
    }

    if(!colinkGetUpgradeState())
        colink_energy_msg_send(COLINK_ENERGY_MSG_UPDATE, NULL, 0);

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
            Log_i("msg id %d", msg.id);
            switch (msg.id)
            {
                case COLINK_ENERGY_MSG_UPDATE:
                {
                    float current = bl0937_getCurrent() / 1000.0f; //(V)
                    float voltage = bl0937_getVoltage() / 1000.0f; //(A)
                    float power   = bl0937_getActivePower() / 1000.0f; //(W)
                    uint64_t energy  = bl0937_getEnergy();  //(W/h)

                    colink_energy_check_alarm(power, current, voltage);

                    if(colink_energy_status_update(power, voltage, current, energy)) {
                        if(DEVICE_ONLINE == colinkGetNetStatus() && s_colinkEnergyEnv.ui_active) {
                            char *ui_data = NULL;
                            colink_cmd_json_packet("uiActive" , &ui_data);
                            if(ui_data) {
                                colinkSendUpdate(ui_data);
                                OS_Free(ui_data);
                            }
                        }
                        ln_mdns_update_plug();
                    }
                    colink_energy_store_record();
                }
                    break;

                case COLINK_ENERGY_MSG_STORE_FORCE:
                    s_colinkEnergyEnv.flash_force_upd_flag = 1;
                    colink_energy_store_record();
                    break;

                case COLINK_ENERGY_MSG_HISTORY_CHECK_UPD:
                    colink_energy_history_record_upd();
                    break;

                case COLINK_ENERGY_MSG_HISTORY_RESET:
                    colink_energy_history_reset();
                    break;

                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
    }
}

void colink_energy_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_energy_msg_t s_msg;
    s_msg.id = msg_id;
    s_msg.len = length;
    if(length) {
        s_msg.msg = OS_Malloc(length);
        memcpy(s_msg.msg, msg, length);
    } else {
        s_msg.msg = NULL;
    }

    OS_QueueSend(&s_colinkEnergyEnv.queue, &s_msg, OS_WAIT_FOREVER);
}

int colink_energy_get_history_Kwh(uint8_t type, char**data)
{
    char *history = NULL;
    int day_num = type;

    if(COLINK_ENERGY_HOSTORY_H100DAYS != type && COLINK_ENERGY_HOSTORY_H186DAYS != type)
        return -1;

    history = OS_Malloc(day_num*6 +1);

    //s_energy_cache.history_energy[0] = 19.11;
    //s_energy_cache.history_energy[1] = 25.81;
    //s_energy_cache.history_energy[2] = 32.05;
    //s_energy_cache.history_energy[3] = 8.30;

    if(history) {
        for(int i=0;i<type;i++) {
            int kwh = (int)(s_energy_cache.history_energy[i] * 100);
            //Log_i("history_energy %f, kwh %d\r\n", s_energy_cache.history_energy[i], kwh);
            char day_kwh_str[6];
            sprintf(day_kwh_str, "%02x%02d%02d", kwh/100, (kwh%100)/10, (kwh%10));
            memcpy(history+i*6, day_kwh_str, 6);
        }
        history[day_num*6] = '\0';
    }
    //Log_i("history %s\r\n", history);
    *data = history;

    return 0;
}

void colink_energy_reset_alarm(void)
{
    memcpy(&s_colinkEnergyEnv.alarm, &s_default_alarm, sizeof(colink_energy_alarm_t));
}

void colink_energy_init(void)
{
    Log_i("colink_energy_init");
    size_t r_len =0;
    uint8_t cf_pin_num = gpio_to_pin_num(&get_colink_usr_cfg()->mps[COLINK_MPS_PIN_CF]);
    uint8_t cf1_pin_num = gpio_to_pin_num(&get_colink_usr_cfg()->mps[COLINK_MPS_PIN_CF1]);
    uint8_t sel_pin_num  = gpio_to_pin_num(&get_colink_usr_cfg()->mps[COLINK_MPS_PIN_SEL]);

    Log_i("cf_pin %d, cf1_pin %d, sel_pin %d", cf_pin_num, cf1_pin_num, sel_pin_num);

    memset(&s_energy_cache, 0, FLASH_ENERGY_DATA_LEN);
    colink_energy_load_record();
    if (ln_kv_has_key(DEVICE_COLINK_MENERGY_ALARM))
    {
        ln_kv_get((const char *)DEVICE_COLINK_MENERGY_ALARM, (void *)(&s_colinkEnergyEnv.alarm), sizeof(colink_energy_alarm_t), &r_len);
    }
    else
    {
        memcpy(&s_colinkEnergyEnv.alarm, &s_default_alarm, sizeof(colink_energy_alarm_t));
    }

    if (ln_kv_has_key(DEVICE_COLINK_BL_RATIO))
    {
        bl0937_ratio_t bl_ratio;
        ln_kv_get((const char *)DEVICE_COLINK_BL_RATIO, (void *)(&bl_ratio), sizeof(bl_ratio), &r_len);
        bl0937_ratio_set(bl_ratio);
    }

    bl0937_timestamp_us_init();
    bl0937_init(cf_pin_num, cf1_pin_num, sel_pin_num, MODE_VOLTAGE);

    if(OS_OK != OS_QueueCreate(&s_colinkEnergyEnv.queue, 16, sizeof(colink_energy_msg_t)))
    {
        LN_ASSERT(1);
    }

    if (OS_OK != OS_TimerCreate(&s_colinkEnergyEnv.timer, OS_TIMER_PERIODIC, colink_energy_tmr_cb, NULL, COLINK_ENERGY_READ_PERIODIC))
    {
        Log_e("OS_TimerCreate fail!");
    }

    if(OS_OK != OS_ThreadCreate(&s_colinkEnergyEnv.thread, "ColinkEnergy", colink_energy_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 4 * 1024))
    {
        LN_ASSERT(1);
    }

    colink_energy_msg_send(COLINK_ENERGY_MSG_UPDATE, NULL, 0);

    if (OS_OK != OS_TimerStart(&s_colinkEnergyEnv.timer))
    {
        Log_e("OS_TimerStart fail!");
    }
}

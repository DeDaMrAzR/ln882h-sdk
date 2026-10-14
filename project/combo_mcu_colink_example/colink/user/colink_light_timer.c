#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv_api.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"

#include <time.h>

#include "colink_list.h"
#include "colink_define.h"
#include "colink_light_timer.h"
#include "flash_partition_table.h"
#include "colink_mcu_driver_port.h"
#include "colink_plug_control.h"


#define LIGHT_TIMER_MAX_NUM                 (LIGHT_SECTOR_SIZE_4KB / sizeof(colink_light_timer))

static OS_Timer_t s_lightTmr;
int tmr_num = 0;
static colinkList light_tmr_list;
uint32_t g_colink_tmr_tick = 0;

int colink_light_tmr_save(void)
{
    int num  = light_tmr_list.node_num;
    //size_t size = 0;
    if(light_tmr_list.node_num > 0)
    {
        if(num > LIGHT_TIMER_MAX_NUM)
            num = LIGHT_TIMER_MAX_NUM;
        colink_light_timer *timer = colinkMalloc(sizeof(colink_light_timer)*num);

        for(int i=0; i<num;i++)
        {
            ListNode *node = colinkListGetNodeFromIndex(&light_tmr_list, i);
            timer[i] = *((colink_light_timer *)node->pbase);
        }

        ln_kv_set(DEVICE_COLINK_TIMR_NUM, &num, sizeof(num));
        //ln_kv_get(DEVICE_COLINK_TIMR_NUM, &num, sizeof(num), &size);
        //Log_i("save timer count %d,%d\r\n",light_tmr_list.node_num, num);

        hal_flash_erase(LIIGHT_TIMER_FLASH_ADDRESS, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(LIIGHT_TIMER_FLASH_ADDRESS, sizeof(colink_light_timer)*num, (uint8_t *)timer);

        colinkFree(timer);
    } else {
        num = 0;
        ln_kv_set(DEVICE_COLINK_TIMR_NUM, &num, sizeof(num));
        hal_flash_erase(LIIGHT_TIMER_FLASH_ADDRESS, LIGHT_SECTOR_SIZE_4KB);
    }
    return 0;
}

int colink_light_tmr_load(void)
{
    int num  = 0;
    size_t size = 0;
    colink_light_timer *timer = NULL;

    if(!ln_kv_has_key(DEVICE_COLINK_TIMR_NUM))
        return -1;

    ln_kv_get(DEVICE_COLINK_TIMR_NUM, &num, sizeof(num), &size);

    if(!num)
        return -1;

    timer = colinkMalloc(sizeof(colink_light_timer)*num);
#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
        hal_flash_read_by_cache(LIIGHT_TIMER_FLASH_ADDRESS, sizeof(colink_light_timer)*num, (uint8_t *)timer);
#else
        hal_flash_read(LIIGHT_TIMER_FLASH_ADDRESS, sizeof(colink_light_timer)*num, timer);
#endif
    for(int i=0; i<num;i++)
    {
        ListNode node;
        node.pbase = (uint8_t *)(&timer[i]);
        node.size = sizeof(colink_light_timer);
        colinkListAddNode(&light_tmr_list, &node);
    }
    Log_i("timer count %d,%d\r\n",light_tmr_list.node_num, num);

    colinkFree(timer);

    return 0;
}

int colink_light_tmr_factory_reset(void)
{
    int num = light_tmr_list.node_num;
    for(int i=0; i<num;i++)
    {
        ListNode *p_node = colinkListGetNodeFromIndex(&light_tmr_list, num-i-1);
        colinkListDelNode(&light_tmr_list, p_node);
    }
    num = 0;

    ln_kv_set(DEVICE_COLINK_TIMR_NUM, &num, sizeof(num));
    hal_flash_erase(LIIGHT_TIMER_FLASH_ADDRESS, LIGHT_SECTOR_SIZE_4KB);

    return 0;
}

int colink_light_tmr_clear(void)
{
    int num = light_tmr_list.node_num;
    for(int i=0; i<num;i++)
    {
        ListNode *p_node = colinkListGetNodeFromIndex(&light_tmr_list, num-i-1);
        colinkListDelNode(&light_tmr_list, p_node);
    }
    Log_i("colink_light_tmr_clear,num %d\r\n",light_tmr_list.node_num);

    return 0;
}

int colink_light_tmr_insert(colink_light_timer *timer)
{
    //bool find = false;

    /*if(light_tmr_list.node_num > 0)
    {
        colink_light_timer *t_timer = NULL;

        for(int i=0; i<light_tmr_list.node_num;i++)
        {
            ListNode *p_node = colinkListGetNodeFromIndex(&light_tmr_list, i+1);
            t_timer = (colink_light_timer *)p_node->pbase;
            if(!colinkStrcmp(timer->mid, t_timer->mid))
            {
                find = true;
                Log_i("find timer %s\r\n",t_timer->mid);
                if(!timer->enable) {
                    colinkListDelNode(&light_tmr_list, p_node);
                } else {
                    *t_timer = *timer;
                }
            }
        }
    }
    if(!find)*/
    if(light_tmr_list.node_num < (LIGHT_TIMER_MAX_NUM-1))
    {
        ListNode node;
        node.pbase = (uint8_t *)timer;
        node.size = sizeof(colink_light_timer);
        colinkListAddNode(&light_tmr_list, &node);
    }
    Log_i("colink_light_tmr_insert,num %d\r\n",light_tmr_list.node_num);

    return 0;
}


void colink_light_parse_time(char *time, colink_light_timer *state)
{
    char *pch;

    if(COLINK_LIGHT_TIMER_ONCE == state->type || COLINK_LIGHT_TIMER_DURATION == state->type) {
        struct tm p;
        //parse time
        pch = strtok(time,"ZT.-:");
        p.tm_year = atoi(pch) - 1900;

        pch = strtok(NULL, "ZT.-:");
        p.tm_mon = atoi(pch) - 1;

        pch = strtok(NULL, "ZT.-:");
        p.tm_mday = atoi(pch);

        pch = strtok(NULL, "ZT.-:");
        p.tm_hour = atoi(pch);

        pch = strtok(NULL, "ZT.-:");
        p.tm_min = atoi(pch);

        pch = strtok(NULL, "ZT.-: ");
        p.tm_sec = atoi(pch);
        Log_i("tm:%d,%d,%d,%d,%d,%d\r\n",p.tm_year, p.tm_mon, p.tm_mday, p.tm_hour ,p.tm_min, p.tm_sec);

        if(COLINK_LIGHT_TIMER_DURATION == state->type) {
            uint32_t period = 0;
            //pch = strtok(NULL, " ");
            pch = strtok(NULL, " ");
            if(pch)
                period = atoi(pch);
            pch = strtok(NULL, " ");
            if(pch) {
                state->dur[0].dur = atoi(pch);
                state->dur[1].dur = period - state->dur[0].dur;
            } else {
                state->dur[0].dur = period;
                state->dur[1].dur = 0;
            }
            Log_i("period %d, duration1:%d,duration2 %d\r\n", period, state->dur[0].dur, state->dur[1].dur);
        }
        //update timep
        state->time = (uint32_t)mktime(&p);
    } else if(COLINK_LIGHT_TIMER_REPEAT == state->type) {
        char *week  = strstr(time, " * * ") + strlen(" * * ");

        pch = strtok(time," ");
        uint8_t min = atoi(pch);
        state->time |= min;

        pch = strtok(NULL," * * ");
        uint8_t hour = atoi(pch);
        state->time |= hour<<8;
        for(int i=0;i<strlen(week);i++)
        {
            if(week[i] >= '0' && week[i] <= '6')
            {
                int n = week[i] - '0';
                state->period |= 1ul << n;
            }
        }
        Log_i("week %s,period 0x%02x\r\n",week, state->period);
        Log_i("hour:%d,min %d\r\n", (state->time>>8 & 0xff), (state->time & 0xff));
    }
}

static void colink_light_timer_convert_onoff(uint8_t *src, uint8_t *dst)
{
    //usrPlugState *sta = colink_plug_get_info()->state;
    uint8_t *old_state = colink_plug_get_info()->plug_old_sta;

    for(int i=0; i<MAX_PLUG_OUTLET_NUM; i++) {
        if(src[i] & 0x02)
            old_state[i] = src[i] & 0x01;
    }
    memcpy(dst, old_state, MAX_PLUG_OUTLET_NUM);
}

static void colink_light_tmr_cb(void *arg)
{
    struct tm *p;
    uint32_t local_timep = get_colink_mcu_handle()->get_timep();
    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
    on_off_val[0] = COLINK_PLUG_TRIGGER_TIMER;

    p = localtime(&local_timep);

    Log_d("timep %d, tm:%d,%d,%d\r\n",local_timep, p->tm_wday, p->tm_hour ,p->tm_min);
    Log_d("timer count %d\r\n",light_tmr_list.node_num);
    //LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", OS_HeapSizeGet(), OS_GetFreeHeapSize());

    if(!local_timep)
        return;

    //g_colink_tmr_tick++;

    if(light_tmr_list.node_num > 0)
    {
        colink_light_timer *timer = NULL;

        for(int i=0; i<light_tmr_list.node_num;i++)
        {
            ListNode *node = colinkListGetNodeFromIndex(&light_tmr_list, i);
            timer = (colink_light_timer *)node->pbase;
            Log_d("timer mid %s,enable %d\r\n", timer->mid, timer->enable);

            if(!timer->enable)
                continue;

            if(COLINK_LIGHT_TIMER_ONCE == timer->type) {
                Log_i("timep %d,time %d\r\n",local_timep, timer->time);
                //检测多次，防止跳过
                if(local_timep == timer->time || (local_timep-1) == timer->time)
                {
                    //colinkListDelNode(&light_tmr_list, node);
                    timer->enable = 0;
                    //memcpy(&on_off_val[2], timer->on_off, MAX_PLUG_OUTLET_NUM);
                    colink_light_timer_convert_onoff(timer->on_off, &on_off_val[2]);
                    Log_i("once timer arrived \r\n");
                    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
                    /*超时需要在一分钟以内，防止机器关机之后，重启直接超过定时时间执行*/
                    /*if((timer->time+60) > local_timep)
                    {
                        LightState *p_state = colink_light_get_state();
                        colink_light_state_hton(&timer->light, p_state);
                        colink_light_msg_send(COLINK_LIGHT_MSG_UPDATE, NULL, 0);
                    }*/
                }
            } else if(COLINK_LIGHT_TIMER_REPEAT == timer->type) {
                Log_i("period 0x%02x, hour %d,min %d\r\n",timer->period, (timer->time>>8&0xff), timer->time&0xff);
                if(timer->period & (1ul << p->tm_wday)
                                && p->tm_hour == (timer->time >> 8 & 0xff)
                                && p->tm_min == (timer->time & 0xff)) {
                    if(!(timer->period & 0x80)) {
                        Log_i("period tragger\r\n");
                        //memcpy(&on_off_val[2], timer->on_off, MAX_PLUG_OUTLET_NUM);
                        colink_light_timer_convert_onoff(timer->on_off, &on_off_val[2]);
                        colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
                    }
                        //colink_light_msg_send(COLINK_LIGHT_MSG_UPDATE, NULL, 0);
                    timer->period |= 0x80;
                } else {
                    timer->period &= 0x7f;
                }
            } else if(COLINK_LIGHT_TIMER_DURATION == timer->type) {
                uint32_t delta_time = 0;
                uint32_t period_0 = 0;
                uint32_t period = 0;
                tmr_duration_t *p_dur = timer->dur;

                if(local_timep >= timer->time) {
                    delta_time = local_timep - timer->time;
                    period_0 = p_dur[0].dur * 60;
                    period = (p_dur[0].dur + p_dur[1].dur)*60;
                    if(!period)
                        continue;
                    //colinkListDelNode(&light_tmr_list, node);
                    Log_i("duration %d, %d, %d\r\n",local_timep, timer->time, delta_time);
                    Log_d("duration %d, %d\r\n", p_dur[0].dur, p_dur[1].dur);
                    if(0 == (delta_time%period)) {
                        Log_i("duration1 on_off %d\r\n", p_dur[0].on_off[0]);
                        //memcpy(&on_off_val[2], timer->dur[0].on_off, MAX_PLUG_OUTLET_NUM);
                        colink_light_timer_convert_onoff(timer->dur[0].on_off, &on_off_val[2]);
                        colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
                    } else if(p_dur[1].dur && (period_0 == (delta_time%period + 1))) {
                        Log_i("duration2 on_off %d\r\n", p_dur[1].on_off[0]);
                        //memcpy(&on_off_val[2], timer->dur[1].on_off, MAX_PLUG_OUTLET_NUM);
                        colink_light_timer_convert_onoff(timer->dur[1].on_off, &on_off_val[2]);
                        colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
                    }
                }
            }
        }
    }
}

void colink_light_timer_init(void)
{
    colinkListInit(&light_tmr_list, 100);
    Log_i("light_tmr_list count %d",light_tmr_list.node_num);

    colink_light_tmr_load();

    Log_i("light_tmr_list count %d",light_tmr_list.node_num);

    if (OS_OK != OS_TimerCreate(&s_lightTmr, OS_TIMER_PERIODIC, colink_light_tmr_cb, NULL, 1000))
    {
        Log_e("OS_TimerCreate fail!");
    }

    if (OS_OK != OS_TimerStart(&s_lightTmr))
    {
        Log_e("OS_TimerStart fail!");
    }
}

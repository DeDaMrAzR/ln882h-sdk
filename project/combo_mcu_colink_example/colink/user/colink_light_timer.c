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

#define LIGHT_TIMER_MAX_NUM                 (LIGHT_SECTOR_SIZE_4KB / sizeof(colink_light_timer))

static OS_Timer_t s_lightTmr;
int tmr_num = 0;
static colinkList light_tmr_list;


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
        hal_flash_read_by_cache(LIIGHT_TIMER_FLASH_ADDRESS, sizeof(colink_light_timer)*num, timer);
#else
        hal_flash_read(LIIGHT_TIMER_FLASH_ADDRESS, sizeof(colink_light_timer)*num, timer);
#endif
    for(int i=0; i<num;i++)
    {
        ListNode node;
        node.pbase = &timer[i];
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
                Log_e("find timer %s\r\n",t_timer->mid);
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
        node.pbase = timer;
        node.size = sizeof(colink_light_timer);
        colinkListAddNode(&light_tmr_list, &node);
    }
    Log_i("colink_light_tmr_insert,num %d\r\n",light_tmr_list.node_num);

    return 0;
}


void colink_light_parse_time(char *time, colink_light_timer *state)
{
    char *pch;

    if(COLINK_LIGHT_TIMER_ONCE == state->type) {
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

        pch = strtok(NULL, "ZT.-:");
        p.tm_sec = atoi(pch);
        Log_i("tm:%d,%d,%d,%d,%d,%d\r\n",p.tm_year, p.tm_mon, p.tm_mday, p.tm_hour ,p.tm_min, p.tm_sec);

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
        Log_e("week %s,period 0x%02x\r\n",week, state->period);
        Log_e("hour:%d,min %d\r\n", (state->time>>8 & 0xff), (state->time & 0xff));
    }
}

static void colink_light_tmr_cb(void *arg)
{
    struct tm *p;
    uint32_t local_timep = get_colink_mcu_handle()->get_timep();;
    bool need_save = false;

    p = localtime(&local_timep);

    Log_d("timep %d, tm:%d,%d,%d\r\n",local_timep, p->tm_wday, p->tm_hour ,p->tm_min);
    Log_d("timer count %d\r\n",light_tmr_list.node_num);
    //LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", OS_HeapSizeGet(), OS_GetFreeHeapSize());

    if(!local_timep)
        return;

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
                if(local_timep >= timer->time)
                {
                    /* 单次的定时器在触发后失效：超时需要在一分钟以内才真正执行，
                       防止机器关机之后重启直接超过定时时间误触发 */
                    if((timer->time+60) > local_timep)
                    {
                        Log_i("once timer [%s] fired, apply action\r\n", timer->mid);
                        colink_apply_timer_action(timer);
                    }
                    timer->enable = 0;
                    need_save = true;   /* 触发/过期后持久化，避免重启重复触发 */
                }
            } else if(COLINK_LIGHT_TIMER_REPEAT == timer->type) {
                Log_i("period 0x%02x, hour %d,min %d\r\n",timer->period, (timer->time>>8&0xff), timer->time&0xff);
                if(timer->period & (1ul << p->tm_wday)
                                && p->tm_hour == (timer->time >> 8 & 0xff)
                                && p->tm_min == (timer->time & 0xff)) {
                    if(!(timer->period & 0x80)) {
                        Log_i("repeat timer [%s] fired, apply action\r\n", timer->mid);
                        colink_apply_timer_action(timer);
                    }
                    timer->period |= 0x80;   /* 标记本分钟已触发，避免每秒重复执行 */
                } else {
                    timer->period &= 0x7f;
                }
            }
        }

        if (need_save) {
            //等下一次设置定时器时，会清空旧记录
            //colink_light_tmr_save();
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



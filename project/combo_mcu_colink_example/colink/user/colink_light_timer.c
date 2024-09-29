#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"

#include <time.h>

#include "colink_list.h"
#include "colink_define.h"
#include "colink_light_timer.h"
#include "flash_partition_table.h"
#include "colink_mcu_driver_port.h"

#define LIIGHT_TIMER_FLASH_ADDRESS          (USER_SPACE_OFFSET + 104 * 1024)
#define LIGHT_SECTOR_SIZE_4KB               (1024 * 4)
#define LIGHT_TIMER_MAX_NUM                 (LIGHT_SECTOR_SIZE_4KB / sizeof(colink_light_timer))

static OS_Timer_t s_lightTmr;
int tmr_num = 0;
static colinkList light_tmr_list;
extern LightState light_state_p;
#if 0
typedef struct {
    tmr_node_t          *next;
    colink_light_timer  *tmr;
} tmr_node_t;

typedef struct {
    tmr_node_t *next;
    int node_num;
} tmr_list_head_t;

static tmr_list_head_t light_tmr_list = {NULL, 0};

int colink_light_tmr_list_add(void)
{
    tmr_node_t *prev = light_tmr_list;
    tmr_node_t *next = light_tmr_list->next;
    for(; NULL != next; prev = next,next = next->next)
    {
        node->tmr = colinkMalloc(sizeof(colink_light_timer));
    }
}
#endif

int colink_light_tmr_save(void)
{
    int num  = light_tmr_list.node_num;
    size_t size = 0;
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
        //Log_e("save timer count %d,%d\r\n",light_tmr_list.node_num, num);

        hal_flash_erase(LIIGHT_TIMER_FLASH_ADDRESS, LIGHT_SECTOR_SIZE_4KB);
        hal_flash_program(LIIGHT_TIMER_FLASH_ADDRESS, sizeof(colink_light_timer)*num, (uint8_t *)timer);

        colinkFree(timer);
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
    Log_e("timer count %d,%d\r\n",light_tmr_list.node_num, num);

    colinkFree(timer);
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
    Log_e("colink_light_tmr_clear,num %d\r\n",light_tmr_list.node_num);

    return 0;
}

int colink_light_tmr_insert(colink_light_timer *timer)
{
    bool find = false;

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
    Log_e("colink_light_tmr_insert,num %d\r\n",light_tmr_list.node_num);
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
        Log_e("tm:%d,%d,%d,%d,%d,%d\r\n",p.tm_year, p.tm_mon, p.tm_mday, p.tm_hour ,p.tm_min, p.tm_sec);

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
    uint32_t local_timep = get_colink_mcu_handle()->timep;

    p = localtime(&local_timep);

    Log_e("timep %d, tm:%d,%d,%d\r\n",local_timep, p->tm_wday, p->tm_hour ,p->tm_min);
    Log_e("timer count %d\r\n",light_tmr_list.node_num);

    if(!local_timep)
        return;

    if(light_tmr_list.node_num > 0)
    {
        colink_light_timer *timer = NULL;

        for(int i=0; i<light_tmr_list.node_num;i++)
        {
            ListNode *node = colinkListGetNodeFromIndex(&light_tmr_list, i);
            timer = (colink_light_timer *)node->pbase;
            Log_e("timer enable %d\r\n", timer->enable);

            if(!timer->enable)
                continue;

            if(COLINK_LIGHT_TIMER_ONCE == timer->type) {
                Log_e("timep %d,time %d\r\n",local_timep, timer->time);
                if(local_timep >= timer->time)
                {
                    //colinkListDelNode(&light_tmr_list, node);
                    timer->enable = 0;
                    /*超时需要在一分钟以内，防止机器关机之后，重启直接超过定时时间执行*/
                    if((timer->time+60) > local_timep)
                    {
                        colink_light_state_hton(&timer->light, &light_state_p);
                        colink_light_update();
                    }
                }
            } else if(COLINK_LIGHT_TIMER_REPEAT == timer->type) {
                Log_e("period 0x%02x, hour %d,min %d\r\n",timer->period, (timer->time>>8&0xff), timer->time&0xff);
                if(timer->period & (1ul << p->tm_wday)
                            && p->tm_hour == (timer->time >> 8 & 0xff)
                            && p->tm_min == (timer->time & 0xff)) {
                    colink_light_state_hton(&timer->light, &light_state_p);
                    if(!(timer->period & 0x80))
                        colink_light_update();
                    timer->period |= 0x80;
                } else {
                    timer->period &= 0x7f;
                }
            }
        }
    }
}

void colink_light_state_hton(timerLightState *src, LightState *dst)
{
    dst->mode   = src->mode;
    dst->on_off = src->on_off;

    switch (src->mode)
    {
        case LIGHT_MODE_WHITE:
        {
            dst->white.br = src->br;
            dst->white.cw = src->cw;
        }
            break;
        case LIGHT_MODE_COLOR:
        {
            dst->color.br = src->br;
            dst->color.r = src->r;
            dst->color.g = src->g;
            dst->color.b = src->b;
        }
            break;
        case LIGHT_MODE_BRIGHT:
        {
            dst->bright.br = src->br;
            dst->bright.cw = src->cw;
            dst->bright.r = src->r;
            dst->bright.g = src->g;
            dst->bright.b = src->b;

        }
            break;
        case LIGHT_MODE_GOOD_NIGHT:
        {
            dst->good_night.br = src->br;
            dst->good_night.cw = src->cw;
            dst->good_night.r = src->r;
            dst->good_night.g = src->g;
            dst->good_night.b = src->b;
        }
            break;
        case LIGHT_MODE_READ:
        {
            dst->read.br = src->br;
            dst->read.cw = src->cw;
            dst->read.r = src->r;
            dst->read.g = src->g;
            dst->read.b = src->b;
        }
            break;
        case LIGHT_MODE_NIGHT_LIGHT:
        {
            dst->night_light.br = src->br;
            dst->night_light.cw = src->cw;
            dst->night_light.r = src->r;
            dst->night_light.g = src->g;
            dst->night_light.b = src->b;
        }
            break;
        case LIGHT_MODE_WORK:
        {
            dst->work.br = src->br;
            dst->work.cw = src->cw;
            dst->work.r = src->r;
            dst->work.g = src->g;
            dst->work.b = src->b;
        }
            break;
        case LIGHT_MODE_PARTY:
        {
            dst->party.br = src->br;
            dst->party.tf = src->tf;
            dst->party.sp = src->sp;
            dst->party.r = src->r;
            dst->party.g = src->g;
            dst->party.b = src->b;
        }
            break;
        case LIGHT_MODE_LEISURE:
        {
            dst->leisure.br = src->br;
            dst->leisure.tf = src->tf;
            dst->leisure.sp = src->sp;
            dst->leisure.r = src->r;
            dst->leisure.g = src->g;
            dst->leisure.b = src->b;
        }
            break;
        case LIGHT_MODE_SOFT:
        {
            dst->soft.br = src->br;
            dst->soft.tf = src->tf;
            dst->soft.sp = src->sp;
            dst->soft.r = src->r;
            dst->soft.g = src->g;
            dst->soft.b = src->b;
        }
            break;
        case LIGHT_MODE_COLORFUL:
        {
            dst->colorful.br = src->br;
            dst->colorful.tf = src->tf;
            dst->colorful.sp = src->sp;
            dst->colorful.r = src->r;
            dst->colorful.g = src->g;
            dst->colorful.b = src->b;
        }
            break;
        case LIGHT_MODE_BRIGHT_CW:
        {
        }
            break;
        case LIGHT_MODE_GOOD_NIGHT_CW:
        {
        }
            break;
        case LIGHT_MODE_READ_CW:
        {
        }
            break;
        case LIGHT_MODE_PARTY_RGB:
        {
        }
            break;
        case LIGHT_MODE_LEISURE_RGB:
        {
        }
            break;
        case LIGHT_MODE_SOFT_RGB:
        {
        }
            break;
        case LIGHT_MODE_COLORFUL_RGB:
        {
        }
            break;
        case LIGHT_MODE_RHYTHM:
        {
        }
            break;
        case LIGHT_MODE_TWICE_KEY:
        {
        }
            break;
        case LIGHT_MODE_LIGHT_SMART_DIMMING:
        {

        }
        default:
            break;
    }
}

void colink_light_state_ntoh(LightState *src, timerLightState *dst)
{
    dst->mode = src->mode;
    dst->on_off = src->on_off;

    switch (src->mode)
    {
        case LIGHT_MODE_WHITE:
        {
            dst->br = src->white.br;
            dst->cw = src->white.cw;
        }
            break;
        case LIGHT_MODE_COLOR:
        {
            dst->br = src->color.br;
            dst->r = src->color.r;
            dst->g = src->color.g;
            dst->b = src->color.b;
        }
            break;
        case LIGHT_MODE_BRIGHT:
        {
            dst->br = src->bright.br;
            dst->cw = src->bright.cw;
            dst->r = src->bright.r;
            dst->g = src->bright.g;
            dst->b = src->bright.b;

        }
            break;
        case LIGHT_MODE_GOOD_NIGHT:
        {
            dst->br = src->good_night.br;
            dst->cw = src->good_night.cw;
            dst->r = src->good_night.r;
            dst->g = src->good_night.g;
            dst->b = src->good_night.b;
        }
            break;
        case LIGHT_MODE_READ:
        {
            dst->br = src->read.br;
            dst->cw = src->read.cw;
            dst->r = src->read.r;
            dst->g = src->read.g;
            dst->b = src->read.b;
        }
            break;
        case LIGHT_MODE_NIGHT_LIGHT:
        {
            dst->br = src->night_light.br;
            dst->cw = src->night_light.cw;
            dst->r = src->night_light.r;
            dst->g = src->night_light.g;
            dst->b = src->night_light.b;
        }
            break;
        case LIGHT_MODE_WORK:
        {
            dst->br = src->work.br;
            dst->cw = src->work.cw;
            dst->r = src->work.r;
            dst->g = src->work.g;
            dst->b = src->work.b;
        }
            break;
        case LIGHT_MODE_PARTY:
        {
            dst->br = src->party.br;
            dst->tf = src->party.tf;
            dst->sp = src->party.sp;
            dst->r = src->party.r;
            dst->g = src->party.g;
            dst->b = src->party.b;

        }
            break;
        case LIGHT_MODE_LEISURE:
        {
            dst->br = src->leisure.br;
            dst->tf = src->leisure.tf;
            dst->sp = src->leisure.sp;
            dst->r = src->leisure.r;
            dst->g = src->leisure.g;
            dst->b = src->leisure.b;

        }
            break;
        case LIGHT_MODE_SOFT:
        {
            dst->br = src->soft.br;
            dst->tf = src->soft.tf;
            dst->sp = src->soft.sp;
            dst->r = src->soft.r;
            dst->g = src->soft.g;
            dst->b = src->soft.b;
        }
            break;
        case LIGHT_MODE_COLORFUL:
        {
            dst->br = src->colorful.br;
            dst->tf = src->colorful.tf;
            dst->sp = src->colorful.sp;
            dst->r = src->colorful.r;
            dst->g = src->colorful.g;
            dst->b = src->colorful.b;
        }
            break;
        case LIGHT_MODE_BRIGHT_CW:
        {
        }
            break;
        case LIGHT_MODE_GOOD_NIGHT_CW:
        {
        }
            break;
        case LIGHT_MODE_READ_CW:
        {
        }
            break;
        case LIGHT_MODE_PARTY_RGB:
        {
        }
            break;
        case LIGHT_MODE_LEISURE_RGB:
        {
        }
            break;
        case LIGHT_MODE_SOFT_RGB:
        {
        }
            break;
        case LIGHT_MODE_COLORFUL_RGB:
        {
        }
            break;
        case LIGHT_MODE_RHYTHM:
        {
        }
            break;
        case LIGHT_MODE_TWICE_KEY:
        {
        }
            break;
        case LIGHT_MODE_LIGHT_SMART_DIMMING:
        {
        }
        default:
            break;
    }
}


void colink_light_timer_init(void)
{
    colinkListInit(&light_tmr_list, 100);
    Log_e("light_tmr_list count %d",light_tmr_list.node_num);

    colink_light_tmr_load();

    Log_e("light_tmr_list count %d",light_tmr_list.node_num);

    if (OS_OK != OS_TimerCreate(&s_lightTmr, OS_TIMER_PERIODIC, colink_light_tmr_cb, NULL, 1000))
    {
        Log_e("OS_TimerCreate fail!");
    }

    if (OS_OK != OS_TimerStart(&s_lightTmr))
    {
        Log_e("OS_TimerStart fail!");
    }
}



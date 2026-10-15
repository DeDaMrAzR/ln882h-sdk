#include "colink_plug_control.h"
#include "colink_light_control.h"
#include "colink_remote_control.h"
#include "colink_mcu_driver_port.h"
#include "colink_lan.h"
#include "colink_network.h"
#include "colink_profile.h"
#include "colink_energy.h"
#include "colink_user_config.h"
#include "colink_factory_test.h"
#include "colink_json_parse.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv_api.h"
#include "hal/hal_flash.h"
#include "usr_ctrl.h"


typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_plug_msg_t;


#define COLINK_PLUG_PLUSE_PERIODIC             (500)

static int colink_plug_has_open(void);


COLINK_PLUG_DRIVER_ADAPTER s_colinkPlugDrvAdapter = {0};

COLINK_PLUG_DRIVER_ADAPTER *colink_plug_get_info(void)
{
    return &s_colinkPlugDrvAdapter;
}

static int colink_plug_on_off(uint8_t on_off, uint8_t outlet)
{
    //gpio_config_t *relay = get_colink_usr_cfg()->relay;
    colink_usr_config *usr_cfg = get_colink_usr_cfg();
    if(outlet > s_colinkPlugDrvAdapter.max_outlet)
        return -1;

    colink_set_pio_func_en(on_off, usr_cfg->relay_act_lvl, &usr_cfg->relay[outlet]);

    //多个继电器同时启动，需要延时，防止同时启动的瞬时功耗过大
    if(on_off)
        OS_MsDelay(100);
#if 0
    if(!on_off) {
        hal_gpio_pin_reset(relay[outlet].port, relay[outlet].pin);
    } else {
        hal_gpio_pin_set(relay[outlet].port, relay[outlet].pin);
        //多个继电器同时启动，需要延时，防止同时启动的瞬时功耗过大
        OS_MsDelay(200);
    }
#endif
    return 0;
}

static void colink_plug_pio_init(void)
{
    gpio_config_t *relay = get_colink_usr_cfg()->relay;

    //1. led display io init
    gpio_init_t_def gpio_init;
    for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
        memset(&gpio_init, 0, sizeof(gpio_init));
        gpio_init.dir   = GPIO_OUTPUT;
        gpio_init.speed = GPIO_NORMAL_SPEED;
        gpio_init.mode  = GPIO_MODE_DIGITAL;
        if(get_colink_usr_cfg()->relay_act_lvl)
            gpio_init.pull  = GPIO_PULL_DOWN;
        else
            gpio_init.pull  = GPIO_PULL_UP;
        gpio_init.pin   = relay[i].pin;
        hal_gpio_init(relay[i].port, &gpio_init);
        //hal_gpio_pin_set(plug_outlet_config_arr[i].port,plug_outlet_config_arr[i].pin);
    }
}

static int colink_plug_has_open(void)
{
    int has_open = 0;
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
        if(p_plug_drv->state[i].on_off) {
            has_open = 1;
            break;
        }
    }

    return has_open;
}

//检查互锁是使能
static int colink_plug_mutex_check(void)
{
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    for(int i=0;i<MAX_PLUG_MUTEX_NUM;i++) {
        if(p_plug_drv->lock[i].num)
            return 1;
    }

    return 0;
}

//获取互锁组别
static int colink_plug_mutex_get_idx(uint8_t ch)
{
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    for(int i=0;i<MAX_PLUG_MUTEX_NUM;i++) {
        for(int j=0;j<p_plug_drv->lock[i].num;j++) {
            if(ch == p_plug_drv->lock[i].ch[j])
                return i;
        }
    }

    return -1;
}

static void colink_plug_pluse_tmr_cb(void *arg)
{
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();
    bool need_update = false;
    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};

    p_plug_drv->timer_count++;

    //上电之后，检测点动功能
    if(1 == p_plug_drv->timer_count) {
        for(int j=0;j<s_colinkPlugDrvAdapter.max_outlet;j++) {
            if(p_plug_drv->state[j].pluse_en)
                p_plug_drv->state[j].pluse_start = p_plug_drv->timer_count;
        }
    }

    for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
        uint32_t detal_time = p_plug_drv->timer_count - p_plug_drv->state[i].pluse_start;
        //LOG(LOG_LVL_INFO, "pluse_tmr_cb:%d,%d,%d\r\n", local_timep, p_plug_drv->state[i].pluse_start, detal_time);
        if(p_plug_drv->state[i].pluse_en && p_plug_drv->state[i].pluse_start \
                                        && ((detal_time*500) > p_plug_drv->state[i].pluse_width)) {
            on_off_val[i+2] = p_plug_drv->state[i].pluse_switch;
            p_plug_drv->state[i].pluse_start = 0;
            need_update = true;
        } else {
            on_off_val[i+2] = p_plug_drv->state[i].on_off;
        }
    }

    if(need_update) {
        LOG(LOG_LVL_INFO, "os half ticks:%d;\r\n", p_plug_drv->timer_count);
        colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
    }
    //old_local_timep = local_timep;

    //colink_plug_msg_send(COLINK_PLUG_MSG_ALARM, NULL, 0);
    //LOG(LOG_LVL_INFO, "Total:%d; Free:%ld;\r\n", OS_HeapSizeGet(), OS_GetFreeHeapSize());
}

static void colink_plug_delay_opr_tmr_cb(void *arg)
{
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};

    memcpy(on_off_val+2, p_plug_drv->plug_old_sta, MAX_PLUG_OUTLET_NUM);
    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, MAX_PLUG_OUTLET_NUM+2);
}

static void colink_plug_ctl_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_plug_msg_t msg = {0};
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();
    int r_len = 0;

    if (ln_kv_has_key(DEVICE_COLINK_PLUG_STATUS))
    {
        ln_kv_get((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)p_plug_drv->state, sizeof(usrPlugState)*MAX_PLUG_OUTLET_NUM, &r_len);

        for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
            if(COLINK_PLUG_STARTUP_OFF == p_plug_drv->state[i].startup)
                p_plug_drv->state[i].on_off = 0;
            else if(COLINK_PLUG_STARTUP_ON == p_plug_drv->state[i].startup)
                p_plug_drv->state[i].on_off = 1;
            colink_plug_on_off(p_plug_drv->state[i].on_off, i);
        }
    }
    for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
        p_plug_drv->plug_old_sta[i] = p_plug_drv->state[i].on_off;
    }
    if (ln_kv_has_key(DEVICE_COLINK_PLUG_MUTEX))
    {
        ln_kv_get((const char *)DEVICE_COLINK_PLUG_MUTEX, (void *)p_plug_drv->lock, sizeof(usrPlugMutex)*MAX_PLUG_MUTEX_NUM, &r_len);
    }

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&s_colinkPlugDrvAdapter.queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            Log_i("msg id %d", msg.id);
            switch (msg.id)
            {
                case COLINK_PLUG_MSG_ONOFF:
                {
                    if(!colinkGetUpgradeState())
                    {
                        uint16_t type = *((uint16_t *)msg.msg);
                        uint8_t *on_off = &msg.msg[2];
                        for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
                            colink_plug_on_off(on_off[i], i);
                            //启动点动功能
                            if(p_plug_drv->state[i].pluse_en) {
                                if(p_plug_drv->state[i].pluse_switch != on_off[i]) {
                                    //if(!p_plug_drv->state[i].pluse_start)
                                    p_plug_drv->state[i].pluse_start = p_plug_drv->timer_count;
                                } else {
                                    p_plug_drv->state[i].pluse_start = 0;
                                }
                            } else {
                                p_plug_drv->state[i].pluse_start = 0;
                            }
                            p_plug_drv->state[i].on_off = on_off[i];
                        }
                        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)p_plug_drv->state, sizeof(usrPlugState)*MAX_PLUG_OUTLET_NUM);
                        //get_colink_energy_handle()->alarm_trigger = 0;
                        if(DEVICE_ONLINE == colinkGetNetStatus()) {
                            if(COLINK_PLUG_TRIGGER_NET != type) {
                                char *switches = NULL;
                                p_plug_drv->plug_trg_type =  type;
                                colink_cmd_json_packet("switches", &switches);
                                if(switches) {
                                    colinkSendUpdate(switches);
                                    OS_Free(switches);
                                }
                                p_plug_drv->plug_trg_type =  0;
                            }
                        }
                        ln_mdns_update_plug();
                        for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
                            p_plug_drv->plug_old_sta[i] = p_plug_drv->state[i].on_off;
                        }
                    }
                    if(!get_colink_factory_test_handle()->enable && !get_colink_factory_test_handle()->bl0937_verify) {
                        colink_light_set_conn_state();
                    }
                }
                    break;

                case COLINK_PLUG_MSG_ALARM:
                {
                    uint16_t type = *((uint16_t *)msg.msg);
                    for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
                        p_plug_drv->state[i].on_off = 0;
                        colink_plug_on_off(0, i);
                        p_plug_drv->state[i].pluse_start = 0;
                    }
                    if(DEVICE_ONLINE == colinkGetNetStatus()) {
                        char *switches = NULL;
                        p_plug_drv->plug_trg_type =  type;
                        colink_cmd_json_packet("switches", &switches);
                        if(switches) {
                            colinkSendUpdate(switches);
                            OS_Free(switches);
                        }
                        p_plug_drv->plug_trg_type =  0;
                    }
                    ln_mdns_update_plug();
                }
                    break;

                case COLINK_PLUG_BUTTON_PRESS:
                {
#if 1
                    uint8_t key_idx = ((usrPlugCtlEvt *)msg.msg)->ch;
                    uint8_t op = ((usrPlugCtlEvt *)msg.msg)->op;
                    int is_open = colink_plug_has_open();

                    if(colinkGetUpgradeState())
                        break;

                    //非总控按键
                    if(key_idx) {
                        uint8_t ch = key_idx-1;
                        int ret = colink_plug_mutex_get_idx(ch);
                        if(ch >= p_plug_drv->max_outlet)
                            break;
                        switch(op)
                        {
                            case COLINK_PLUG_OPR_OFF:
                                    p_plug_drv->plug_old_sta[ch] = 0;
                                break;
                            case COLINK_PLUG_OPR_ON:
                                    p_plug_drv->plug_old_sta[ch] = 1;
                                break;
                            case COLINK_PLUG_OPR_TOGGLE:
                                p_plug_drv->plug_old_sta[ch] = !p_plug_drv->plug_old_sta[ch];
                                break;
                            default:
                                break;
                        }
                        //当打开继电器，且有互锁功能的时候，关闭其他通道
                        if(ret >= 0 && p_plug_drv->plug_old_sta[ch]) {
                            for(int j=0;j<p_plug_drv->lock[ret].num;j++) {
                                if(ch != p_plug_drv->lock[ret].ch[j])
                                    p_plug_drv->plug_old_sta[p_plug_drv->lock[ret].ch[j]] = 0;
                            }
                        }
                    } else {//总控按键
                        //互锁使能状态下，总控不生效
                        if(colink_plug_mutex_check())
                            break;
                        for(int i=0;i<p_plug_drv->max_outlet;i++) {
                            switch(op)
                            {
                                case COLINK_PLUG_OPR_OFF:
                                        p_plug_drv->plug_old_sta[i] = 0;
                                    break;
                                case COLINK_PLUG_OPR_ON:
                                        p_plug_drv->plug_old_sta[i] = 1;
                                    break;
                                case COLINK_PLUG_OPR_TOGGLE:
                                    if(is_open)
                                        p_plug_drv->plug_old_sta[i] = 0;
                                    else
                                        p_plug_drv->plug_old_sta[i] = 1;
                                    break;
                                default:
                                    break;
                            }
                        }
                    }
                    OS_TimerStop(&s_colinkPlugDrvAdapter.timer_key);
                    OS_TimerStart(&s_colinkPlugDrvAdapter.timer_key);
#else
                    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
                    uint8_t key_idx = ((usrPlugCtlEvt *)msg.msg)->ch;
                    uint8_t op = ((usrPlugCtlEvt *)msg.msg)->op;
                    int is_open = colink_plug_has_open();

                    memset(on_off_val, 0, MAX_PLUG_OUTLET_NUM+2);
                    //非总控按键
                    if(key_idx) {
                        uint8_t ch = key_idx-1;
                        int ret = colink_plug_mutex_get_idx(ch);
                        for(int i=0;i<p_plug_drv->max_outlet;i++) {
                            if(i == ch)
                                on_off_val[i+2] = !p_plug_drv->state[i].on_off;
                            else
                                on_off_val[i+2] = p_plug_drv->state[i].on_off;
                        }
                        if(ret >= 0) {
                            for(int j=0;j<p_plug_drv->lock[ret].num;j++) {
                                if(ch != p_plug_drv->lock[ret].ch[j])
                                    on_off_val[p_plug_drv->lock[ret].ch[j]+2] = 0;
                            }
                        }
                    } else {//总控按键
                        //互锁使能状态下，总控不生效
                        if(colink_plug_mutex_check())
                            break;
                        for(int i=0;i<p_plug_drv->max_outlet;i++) {
                            switch(op)
                            {
                                case COLINK_PLUG_OPR_OFF:
                                        on_off_val[i+2] = 0;
                                    break;
                                case COLINK_PLUG_OPR_ON:
                                        on_off_val[i+2] = 1;
                                    break;
                                case COLINK_PLUG_OPR_TOGGLE:
                                    if(is_open)
                                        on_off_val[i+2] = 0;
                                    else
                                        on_off_val[i+2] = 1;
                                    break;
                                default:
                                    break;
                            }
                        }
                    }
                    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, MAX_PLUG_OUTLET_NUM+2);
#endif
                }
                    break;
#if 0
                case COLINK_PLUG_REMOTE_CONTROL:
                {
                    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
                    uint8_t key_idx = ((remote_ctl_evt_t *)msg.msg)->ch;
                    uint8_t op = ((remote_ctl_evt_t *)msg.msg)->op;
                    //colink_usr_config *usr_cfg = get_colink_usr_cfg();
                    int is_open = colink_plug_has_open();

                    memset(on_off_val, 0, MAX_PLUG_OUTLET_NUM+2);

                    //非总控按键
                    if(key_idx) {
                        uint8_t ch = key_idx-1;
                        int ret = colink_plug_mutex_get_idx(ch);
                        on_off_val[ch+2] = !p_plug_drv->state[ch].on_off;
                        if(ret >= 0) {
                            for(int j=0;j<p_plug_drv->lock[ret].num;j++) {
                                if(ch != p_plug_drv->lock[ret].ch[j])
                                    on_off_val[p_plug_drv->lock[ret].ch[j]+2] = 0;
                            }
                        }
                    } else {//总控按键
                        //互锁使能状态下，总控不生效
                        if(colink_plug_mutex_check())
                            break;
                        for(int i=0;i<p_plug_drv->max_outlet;i++) {
                            switch(op)
                            {
                                case COLINK_PLUG_CTL_OFF:
                                        on_off_val[i+2] = 0;
                                    break;
                                case COLINK_PLUG_CTL_ON:
                                        on_off_val[i+2] = 1;
                                    break;
                                case COLINK_PLUG_CTL_TOGGLE:
                                    if(is_open)
                                        on_off_val[i+2] = 0;
                                    else
                                        on_off_val[i+2] = 1;
                                    break;
                                default:
                                    break;
                            }
                        }
                    }
                    colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, MAX_PLUG_OUTLET_NUM+2);
                }
                    break;
#endif
                case COLINK_PLUG_MSG_UPD_DST:
                {
                    //char query_time[] = "[\"TZ\", \"timers\"]";
                    char query_time[] = "[\"TZ\"]";
                    colinkSendQuery(query_time);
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

void colink_plug_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_plug_msg_t s_msg;
    s_msg.id = msg_id;
    s_msg.len = length;
    if(length) {
        s_msg.msg = OS_Malloc(length);
        memcpy(s_msg.msg, msg, length);
    } else {
        s_msg.msg = NULL;
    }
    Log_i("colink_plug_msg_send");

    OS_QueueSend(&s_colinkPlugDrvAdapter.queue, &s_msg, OS_WAIT_FOREVER);
}

void colink_plug_control_init(void)
{
    Log_i("colink_plug_control_init");
    memset(&s_colinkPlugDrvAdapter, 0, sizeof(COLINK_PLUG_DRIVER_ADAPTER));

    s_colinkPlugDrvAdapter.max_outlet = get_colink_usr_cfg()->relay_num;
    s_colinkPlugDrvAdapter.plug_has_open = colink_plug_has_open;

    colink_plug_pio_init();

    if(OS_OK != OS_QueueCreate(&s_colinkPlugDrvAdapter.queue, 16, sizeof(colink_plug_msg_t)))
    {
        LN_ASSERT(1);
    }

    if (OS_OK != OS_TimerCreate(&s_colinkPlugDrvAdapter.timer, OS_TIMER_PERIODIC, colink_plug_pluse_tmr_cb, NULL, COLINK_PLUG_PLUSE_PERIODIC))
    {
        Log_e("OS_TimerCreate fail!");
    }
    if (OS_OK != OS_TimerCreate(&s_colinkPlugDrvAdapter.timer_key, OS_TIMER_ONCE, colink_plug_delay_opr_tmr_cb, NULL, 50))
    {
        Log_e("OS_TimerCreate fail!");
    }

    if(OS_OK != OS_ThreadCreate(&s_colinkPlugDrvAdapter.thread, "ColinkPlug", colink_plug_ctl_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 4 * 1024))
    {
        LN_ASSERT(1);
    }

    if (OS_OK != OS_TimerStart(&s_colinkPlugDrvAdapter.timer))
    {
        Log_e("OS_TimerStart fail!");
    }
}

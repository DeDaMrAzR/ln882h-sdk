#include "colink_plug_control.h"
#include "colink_mcu_driver_port.h"
#include "colink_lan.h"
#include "colink_network.h"
#include "colink_profile.h"
#include "colink_energy.h"
#include "colink_user_config.h"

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



typedef struct {
    uint32_t    port;
    gpio_pin_t  pin;
} gpio_config_t;


static gpio_config_t plug_outlet_config_arr[] = {
    {COLINK_RELAY1_PORT,    COLINK_RELAY1_PIN},        //control mod
    //{GPIOA_BASE,    GPIO_PIN_11},        //ble connect
    //{GPIOB_BASE,    GPIO_PIN_6},        //control mod control
};

#define PLUG_OUTLET_NUM         (sizeof(plug_outlet_config_arr)/sizeof(plug_outlet_config_arr[0]))
#define COLINK_PLUG_PLUSE_PERIODIC             (500)

static int colink_plug_has_open(void);


COLINK_PLUG_DRIVER_ADAPTER s_colinkPlugDrvAdapter = {0};

COLINK_PLUG_DRIVER_ADAPTER *colink_plug_get_info(void)
{
    return &s_colinkPlugDrvAdapter;
}

static int colink_plug_on_off(uint8_t on_off, uint8_t outlet)
{
    uint32_t port;
    uint16_t pin;
    colink_usr_config *usr_cfg = get_colink_usr_cfg();
    if(outlet > s_colinkPlugDrvAdapter.max_outlet)
        return -1;

    if(usr_cfg->has && usr_cfg->relay_num) {
        port = !usr_cfg->relay[outlet].port ? GPIOA_BASE : GPIOB_BASE;
        pin = GPIO_PIN_0 << usr_cfg->relay[outlet].pin;
    } else {
        port = plug_outlet_config_arr[outlet].port;
        pin  = plug_outlet_config_arr[outlet].pin;
    }

    if(!on_off) {
        hal_gpio_pin_reset(port, pin);
    } else {
        hal_gpio_pin_set(port,pin);
    }
    return 0;
}

static void colink_plug_pio_init(void)
{
    pio_cfg_t *pio_cfg = get_colink_usr_cfg()->relay;

    //1. led display io init
    gpio_init_t_def gpio_init;
    for(int i=0;i<s_colinkPlugDrvAdapter.max_outlet;i++) {
        memset(&gpio_init, 0, sizeof(gpio_init));
        gpio_init.dir   = GPIO_OUTPUT;

        gpio_init.speed = GPIO_NORMAL_SPEED;
        gpio_init.mode  = GPIO_MODE_DIGITAL;
        gpio_init.pull  = GPIO_PULL_DOWN;
        if(get_colink_usr_cfg()->has && get_colink_usr_cfg()->relay_num)
        {
            gpio_init.pin   = GPIO_PIN_0 << pio_cfg[i].pin;
            hal_gpio_init(!pio_cfg[i].port ? GPIOA_BASE : GPIOB_BASE, &gpio_init);
        } else {
            gpio_init.pin   = plug_outlet_config_arr[i].pin;
            hal_gpio_init(plug_outlet_config_arr[i].port, &gpio_init);
        }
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
        if(p_plug_drv->state[i].pluse_start && ((detal_time*500) > p_plug_drv->state[i].pluse_width)) {
            on_off_val[i+2] = p_plug_drv->state[i].pluse_switch;
            p_plug_drv->state[i].pluse_start = 0;
            need_update = true;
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

    //colink_plug_on_off(1, 0);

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
                        if(DEVICE_ONLINE == colinkGetNetStatus())
                        {
                            char *switches = NULL;
                            p_plug_drv->plug_trg_type =  type;
                            colink_cmd_json_packet("switches", &switches);
                            if(switches) {
                                colinkSendUpdate(switches);
                                OS_Free(switches);
                            }
                            p_plug_drv->plug_trg_type =  0;
                            ln_mdns_update_plug();
                        }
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
                        ln_mdns_update_plug();
                    }
                }
                    break;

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

    if(get_colink_usr_cfg()->has && get_colink_usr_cfg()->relay_num)
        s_colinkPlugDrvAdapter.max_outlet = get_colink_usr_cfg()->relay_num;
    else
        s_colinkPlugDrvAdapter.max_outlet = PLUG_OUTLET_NUM;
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

    if(OS_OK != OS_ThreadCreate(&s_colinkPlugDrvAdapter.thread, "ColinkPlug", colink_plug_ctl_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 4 * 1024))
    {
        LN_ASSERT(1);
    }

    if (OS_OK != OS_TimerStart(&s_colinkPlugDrvAdapter.timer))
    {
        Log_e("OS_TimerStart fail!");
    }
}



#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "flash_partition_table.h"
#include "ln_pwm.h"
#include "hal/hal_gpio.h"

#include "colink_light_control.h"
#include "colink_plug_control.h"
#include "colink_upgrade.h"
#include "colink_network.h"
#include "colink_profile.h"
#include "colink_json_parse.h"
#include "colink_factory_test.h"
#include "colink_user_config.h"

static OS_Thread_t g_light_ctl_thread;
static OS_Queue_t g_light_ctl_queue;

#define LED_STATE(onoff, delay)    {onoff, delay}

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_light_msg_t;

typedef struct {
    uint8_t led_state;
    uint32_t delay;
} led_action_t ;

typedef struct {
    int act_num;
    led_action_t *act;
} led_action_config_t;

led_action_t g_led_mode_normal[] =
{
    LED_STATE(1, 2000),
};

led_action_t g_led_mode_no_wifi[] =
{
    LED_STATE(1, 100),
    LED_STATE(0, 1900),
};

led_action_t g_led_mode_no_server[] =
{
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 1700),
};

led_action_t g_led_mode_unregister[] =
{
    LED_STATE(1, 1000),
    LED_STATE(0, 1000),
};

led_action_t g_led_mode_upgrade[] =
{
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 1500),
};

led_action_t g_led_mode_ble_pair[] =
{
    LED_STATE(0, 200),
    LED_STATE(1, 200),
    LED_STATE(0, 200),
    LED_STATE(1, 200),
    LED_STATE(0, 200),
    LED_STATE(1, 1000),
};

led_action_t g_led_mode_ap_pair[] =
{
    LED_STATE(1, 200),
    LED_STATE(0, 200),
    LED_STATE(1, 200),
    LED_STATE(0, 200),
    LED_STATE(1, 200),
    LED_STATE(0, 200),
    LED_STATE(1, 200),
    LED_STATE(0, 200),
    LED_STATE(1, 200),
    LED_STATE(0, 200),
};


led_action_t g_led_mode_factory[] =
{
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 100),
    LED_STATE(1, 100),
    LED_STATE(0, 1100),
};

led_action_t g_led_mode_verify_ok[] =
{
    LED_STATE(1, 2000),
};

led_action_t g_led_mode_verify_fail[] =
{
    LED_STATE(0, 2000),
};

led_action_t g_led_mode_plug_on[] =
{
    LED_STATE(1, 200),
};

led_action_t g_led_mode_plug_off[] =
{
    LED_STATE(0, 200),
};


static uint8_t g_led_mode_state = COLINK_LIGHT_MODE_NO_WIFI;

static led_action_config_t g_led_config[COLINK_LIGHT_MODE_MAX] = {
    {sizeof(g_led_mode_normal)/sizeof(led_action_t), g_led_mode_normal},
    {sizeof(g_led_mode_no_wifi)/sizeof(led_action_t), g_led_mode_no_wifi},
    {sizeof(g_led_mode_no_server)/sizeof(led_action_t), g_led_mode_no_server},
    {sizeof(g_led_mode_unregister)/sizeof(led_action_t), g_led_mode_unregister},
    {sizeof(g_led_mode_upgrade)/sizeof(led_action_t), g_led_mode_upgrade},
    {sizeof(g_led_mode_ble_pair)/sizeof(led_action_t), g_led_mode_ble_pair},
    {sizeof(g_led_mode_ap_pair)/sizeof(led_action_t), g_led_mode_ap_pair},
    {sizeof(g_led_mode_factory)/sizeof(led_action_t), g_led_mode_factory},
    {sizeof(g_led_mode_verify_ok)/sizeof(led_action_t), g_led_mode_verify_ok},
    {sizeof(g_led_mode_verify_fail)/sizeof(led_action_t), g_led_mode_verify_fail},
    {sizeof(g_led_mode_plug_on)/sizeof(led_action_t), g_led_mode_plug_on},
    {sizeof(g_led_mode_plug_off)/sizeof(led_action_t), g_led_mode_plug_off},
};

static void colink_light_app_task_entry(void *params)
{
    LN_UNUSED(params);
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();
    gpio_config_t *led = &get_colink_usr_cfg()->led;

    while(1)
    {
#if 0
        //在设备在线状态下，指示通断器状态
        //Log_e("%d,%d", colinkGetNetStatus(), colinkGetUpgradeState());
        if(DEVICE_ONLINE == colinkGetNetStatus() && !colinkGetUpgradeState())
        {
            if(colink_plug_get_info()->plug_has_open())
                hal_gpio_pin_reset(led->port, led->pin);
            else
                hal_gpio_pin_set(led->port, led->pin);
            OS_MsDelay(200);
        }
        else //在设备不在线状态下，指示网络状态
#endif
        {
            led_action_config_t *config = &g_led_config[g_led_mode_state];
            for(int i = 0;i < config->act_num; i++)
            {
                //Log_i("led state: %d, %d", config->act[i].led_state, config->act[i].delay);
                if(config->act[i].led_state)
                    hal_gpio_pin_reset(led->port, led->pin);
                else
                    hal_gpio_pin_set(led->port, led->pin);

                /*if(COLINK_LIGHT_MODE_NORMAL == g_led_mode_state && !p_mcu_drv->cfg.led_online) {
                    hal_gpio_pin_set(COLINK_NET_LED_PORT, COLINK_NET_LED_PIN);
                }*/
                OS_MsDelay(config->act[i].delay);
            }
        }

        //流水灯模式
        while(get_colink_factory_test_handle()->waterlamp_enable)
            OS_MsDelay(100);

        /*if(OS_OK == OS_QueueReceive(&g_light_ctl_queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            Log_e("msg id %d", msg.id);
        }*/
    }
}

void colink_light_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_light_msg_t light_msg;
    light_msg.id = msg_id;
    light_msg.len = length;
    if(length) {
        light_msg.msg = OS_Malloc(length);
        memcpy(light_msg.msg, msg, length);
    } else {
        light_msg.msg = NULL;
    }

    OS_QueueSend(&g_light_ctl_queue, &light_msg, OS_WAIT_FOREVER);
}

static int colink_light_pio_init(void)
{
    colink_usr_config *usr_cfg = get_colink_usr_cfg();

    gpio_init_t_def B3Config;
    B3Config.dir = GPIO_OUTPUT;
    B3Config.speed = GPIO_HIGH_SPEED;
    B3Config.mode  = GPIO_MODE_DIGITAL;
    B3Config.pull  = GPIO_PULL_UP;
    B3Config.pin   = usr_cfg->led.pin;
    hal_gpio_init(usr_cfg->led.port, &B3Config);


    if(usr_cfg->backlight_en) {
        gpio_init_t_def B3Config;
        B3Config.dir = GPIO_OUTPUT;
        B3Config.speed = GPIO_HIGH_SPEED;
        B3Config.mode  = GPIO_MODE_DIGITAL;
        B3Config.pull  = GPIO_PULL_UP;
        B3Config.pin   = usr_cfg->backlight.pin;
        hal_gpio_init(usr_cfg->backlight.port, &B3Config);
    }
    //hal_gpio_pin_set(port, COLINK_NET_LED_PIN);
}

int colink_light_set_mode(uint8_t mode)
{
    if(mode >= COLINK_LIGHT_MODE_MAX)
        return -1;
    Log_i("led mode: %d", mode);

    g_led_mode_state = mode;

    return 0;
}

int colink_light_set_backlight(uint8_t on_off)
{
    colink_usr_config *usr_cfg = get_colink_usr_cfg();

    if(usr_cfg->backlight_en)
        return -1;
    Log_i("backlight: %d", on_off);
    if(!on_off)
        hal_gpio_pin_set(usr_cfg->backlight.port, usr_cfg->backlight.port);
    else
        hal_gpio_pin_reset(usr_cfg->backlight.port, usr_cfg->backlight.port);

    return 0;
}


int colink_light_control_init(void)
{
    colink_light_pio_init();

    if(OS_OK != OS_ThreadCreate(&g_light_ctl_thread, "ColinkLe", colink_light_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 1024))
    {
        LN_ASSERT(1);
    }
    /*if(OS_OK != OS_QueueCreate(&g_light_ctl_queue, 64, sizeof(colink_light_msg_t)))
    {
        LN_ASSERT(1);
    }*/

    return 0;
}

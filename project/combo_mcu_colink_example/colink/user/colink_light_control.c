#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "flash_partition_table.h"
#include "ln_pwm.h"

#include "colink_light_control.h"
#include "colink_network.h"
#include "colink_profile.h"
#include "colink_json_parse.h"
#include "json/cJSON.h"
#include "i2c_gpio.h"

static OS_Thread_t g_light_ctl_thread;
static OS_Thread_t g_thread_rhythm;
static OS_Queue_t g_light_ctl_queue;

#define COLINK_LIGHT_CFG_FLASH_ADDRESS          (USER_SPACE_OFFSET)
#define COLINK_LIGHT_CFG_SIZE                   (4 * 1024)

#define COLINK_LIGHT_CFG_LEN                    (COLINK_LIGHT_CFG_SIZE)

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_light_msg_t;

struct hw_int_cfg_arr {
    int         value;
    const char *key;
};

enum {
    int_type_pair_onoff_count = 0,
    int_type_pair_timeout,
    int_type_current_cw,
    int_type_current_rgb,
    int_type_white_balance_r,
    int_type_white_balance_g,
    int_type_white_balance_b,
    int_type_low_br,
    int_type_max_br_cw,
    int_type_max_br_rgb,
    int_type_power_cw,
    int_type_power_rgb,
    int_type_change_time,
    int_type_slowly_on_time,
    int_type_slowly_off_time,
    int_type_max
};

extern     int g_match_change_thed_times;
extern     int colink_match_timeout;

struct hw_int_cfg_arr g_hw_int_cfg_arr[15] = {
    {-1, "pair_onoff_count"},
    {-1, "pair_timeout"},
    {-1, "current_cw"},
    {-1, "current_rgb"},
    {-1, "white_balance_r"},
    {-1, "white_balance_g"},
    {-1, "white_balance_b"},
    {-1, "low_br"},
    {-1, "max_br_cw"},
    {-1, "max_br_rgb"},
    {-1, "power_cw"},
    {-1, "power_rgb"},
    {-1, "change_time"},
    {-1, "slowly_on_time"},
    {-1, "slowly_off_time"},
};

CoolkitLightInfo light_info_p = {
    .device_type = DEVICE_INIT_TYPE,

     .driver_mode = DEVICE_DRIVER_IIC_BP5758D,
     .output_chl[0] = DEVICE_INIT_OUTPUT_CHANNEL_1,
     .output_chl[1] = DEVICE_INIT_OUTPUT_CHANNEL_2,
     .output_chl[2] = DEVICE_INIT_OUTPUT_CHANNEL_3,
     .output_chl[3] = DEVICE_INIT_OUTPUT_CHANNEL_4,
     .output_chl[4] = DEVICE_INIT_OUTPUT_CHANNEL_5,

    //.driver_mode = DEVICE_DRIVER_PWM_05,
    //.output_chl[0] = DEVICE_INIT_OUTPUT_CHANNEL_5,
    //.output_chl[1] = DEVICE_INIT_OUTPUT_CHANNEL_4,
    //.output_chl[2] = DEVICE_INIT_OUTPUT_CHANNEL_3,
    //.output_chl[3] = DEVICE_INIT_OUTPUT_CHANNEL_2,
    //.output_chl[4] = DEVICE_INIT_OUTPUT_CHANNEL_1,

    .pwm_freq.cw = DEVICE_INIT_PWM_FREQ_CW,
    .pwm_freq.rgb = DEVICE_INIT_PWM_FREQ_RGB,
    .current.cw = DEVICE_INIT_CURRENT_CW,
    .current.rgb = DEVICE_INIT_CURRENT_RGB,
    .white_balance.r = DEVICE_INIT_WHITE_BALANCE_R,
    .white_balance.g = DEVICE_INIT_WHITE_BALANCE_G,
    .white_balance.b = DEVICE_INIT_WHITE_BALANCE_B,
    .low_br = DEVICE_INIT_BRIGHTNESS_LOW,
    .max_br.cw = DEVICE_INIT_BRIGHTNESS_MAX_CW,
    .max_br.rgb = DEVICE_INIT_BRIGHTNESS_MAX_RGB,
    .power_cw = DEVICE_INIT_POWER_CW,
    .power_rgb = DEVICE_INIT_POWER_RGB,
    .change_time = DEVICE_INIT_CHANGE_TIME,
    .slowly_on_time = DEVICE_INIT_SLOWLY_ON_TIME,
    .slowly_off_time = DEVICE_INIT_SLOWLY_OFF_TIME,
    .led_beads.enable = DEVICE_INIT_LED_BEADS_STATUS,
    .led_beads.cw_gamma_point = DEVICE_INIT_LED_BEADS_GAMMA_POINT_CW,
    .led_beads.cw_gamma = DEVICE_INIT_LED_BEADS_GAMMA_CW,
    .led_beads.rgb_gamma_point = DEVICE_INIT_LED_BEADS_GAMMA_POINT_RGB,
    .led_beads.rgb_gamma = DEVICE_INIT_LED_BEADS_GAMMA_RGB,
    .led_beads.rgb_bead.red_x = 6847,
    .led_beads.rgb_bead.red_y = 3107,
    .led_beads.rgb_bead.red_Y = 156060,
    .led_beads.rgb_bead.green_x = 2868,
    .led_beads.rgb_bead.green_y = 5947,
    .led_beads.rgb_bead.green_Y = 1490600,
    .led_beads.rgb_bead.blue_x = 1515,
    .led_beads.rgb_bead.blue_y = 295,
    .led_beads.rgb_bead.blue_Y = 182010,

    .local_key.enable = DEVICE_INIT_LOCAL_KEY_STATUS,
    .local_key.io = DEVICE_INIT_LOCAL_KEY_GPIO,
    .local_key.level = DEVICE_INIT_LOCAL_KEY_LEVEL,
};

LightState light_state_p = {0};

static usr_colink_rgb_test()
{
    log_printf("coolkit light lib test start!!\r\n");

    /**< The following is the test code. For device functions, refer to the actual requirements document */ 
    coolkitLightSetOnoff(1);
    //coolkitLightGetState(&light_state_p);
    log_printf("get onoff : %d\n", light_state_p.on_off);

    log_printf("Power on the maximum brightness cold light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetWhiteMode(100, 100);

    log_printf("factory test!(semi-finished product)\r\n");
    OS_MsDelay(1000);
    coolkitLightEnterFactoryMode();

    log_printf("Confirm whether the equipment has been in the production test process before!(finished product)\r\n");
    OS_MsDelay(10000);
    coolkitLightIsInAgingTest();

    log_printf("Device signal is abnormal, output prompt light effect!(finished product)\r\n");
    OS_MsDelay(1000);
    coolkitLightAgeTestRssiLow();

#if 0
    log_printf("The equipment starts the production test process 1, that is, the aging process!(finished product)\r\n");
    OS_MsDelay(10000);
    coolkitLightStartFactoryProcess1AndAgingTest();
#endif

#if 0
    log_printf("The equipment starts the production test process 2!(finished product)\r\n");
    OS_MsDelay(10000);
    coolkitLightStartFactoryProcess2();
#endif

    log_printf("pair mode, breathe!\r\n");
    OS_MsDelay(10000);
    coolkitLightSetHintEffect(LIGHT_EFFECT_PAIRING_SLOW_FLASH);


    log_printf("Distribution network success, maximum brightness warm light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetWhiteMode(100, 0);

    log_printf("Dimmed, red!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetColorMode(100, 255, 0, 0);

    log_printf("Dimmed, green!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetColorMode(100, 0, 255, 0);

    log_printf("Dimmed, blue!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetColorMode(100, 0, 0, 255);

    log_printf("off light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetOnoff(0);

    log_printf("on light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetOnoff(1);

    log_printf("Scene mode, bright!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_BRIGHT, 0, 0);

    log_printf("Scene mode, night light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_NIGHT_LIGHT, 0, 0);

    log_printf("Scene mode, good night!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_GOOD_NIGHT, 0, 0);

    log_printf("Scene mode, read!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_READ, 0, 0);

    // log_printf("Scene mode, work!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_WORK, 100, 0);

    // log_printf("Scene mode, bright cw!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_BRIGHT_CW, 100, 0);

    // log_printf("Scene mode, good night cw!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_GOOD_NIGHT_CW, 100, 0);

    // log_printf("Scene mode, read cw!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_READ_CW, 100, 0);


    log_printf("Scene mode, party + static mode!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetDynamicSceneMode(LIGHT_MODE_PARTY, 80, 0, 255, 98, LIGHT_TF_STATIC_MODE, 1);

    log_printf("Scene mode, party + gradient mode!\r\n");
    OS_MsDelay(5000);
    coolkitLightSetDynamicSceneMode(LIGHT_MODE_PARTY, 80, 0, 255, 98, LIGHT_TF_GRADIENT_MODE, 1);

    log_printf("Scene mode, party + jump mode!\r\n");
    OS_MsDelay(5000);
    coolkitLightSetDynamicSceneMode(LIGHT_MODE_PARTY, 80, 0, 255, 98, LIGHT_TF_JUMP_MODE, 1);
    OS_MsDelay(5000);

    RgbList rgb_list = {
        .rgb_info[0].r = 255,
        .rgb_info[0].g = 0,
        .rgb_info[0].b = 0,
        .rgb_info[0].set_flag = 1,

        .rgb_info[1].r = 0,
        .rgb_info[1].g = 255,
        .rgb_info[1].b = 0,
        .rgb_info[1].set_flag = 1,

        .rgb_info[2].r = 0,
        .rgb_info[2].g = 0,
        .rgb_info[2].b = 255,
        .rgb_info[2].set_flag = 1,

        .rgb_info[3].r = 255,
        .rgb_info[3].g = 255,
        .rgb_info[3].b = 0,
        .rgb_info[3].set_flag = 1,

        .rgb_info[4].r = 255,
        .rgb_info[4].g = 0,
        .rgb_info[4].b = 255,
        .rgb_info[4].set_flag = 1,

        .rgb_info[5].r = 255,
        .rgb_info[5].g = 0,
        .rgb_info[5].b = 255,
        .rgb_info[5].set_flag = 1,

        .rgb_info[6].r = 0,
        .rgb_info[6].g = 255,
        .rgb_info[6].b = 255,
        .rgb_info[6].set_flag = 1,

        .rgb_info[7].r = 255,
        .rgb_info[7].g = 255,
        .rgb_info[7].b = 255,
        .rgb_info[7].set_flag = 1,
    };

    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(1000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 100, LIGHT_TF_JUMP_MODE, 30, rgb_list);

    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(5000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 100, LIGHT_TF_FLASH_MODE, 50, rgb_list);
    
    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(5000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 80, LIGHT_TF_GRADIENT_MODE, 80, rgb_list);

    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(5000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 80, LIGHT_TF_BREATH_MODE, 80, rgb_list);

    log_printf("rhythm mode!\r\n");
    OS_MsDelay(5000);
    coolkitLightSetRhythmMode(100, 255, 255, 100);
    /**< The configuration item is restored to factory Settings */
    // coolkitLightSetDefault();

}

static int colink_light_update(void)
{
    LightState *p = colink_light_get_state();
    log_printf("colink_light_update onoff:%d,mode %d\r\n",p->on_off, p->mode);
    char *light_data = NULL;

    if(DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_json_packet(&light_data);
        if(light_data){
            colinkSendUpdate(light_data);
            ln_mdns_update(light_data, strlen(light_data));
            OS_Free(light_data);
        }
    }

    if(!p->on_off)
        goto __exit;

    switch (p->mode)
    {
        case LIGHT_MODE_WHITE:
        {
            coolkitLightSetWhiteMode(p->white.br, p->white.cw);
        }
            break;
        case LIGHT_MODE_COLOR:
        {
            coolkitLightSetColorMode(p->color.br, p->color.r, p->color.g, p->color.b);
        }
            break;
        case LIGHT_MODE_BRIGHT:
        {
            coolkitLightSetStaticSceneMode(p->mode, p->bright.br, p->bright.cw);
        }
            break;
        case LIGHT_MODE_GOOD_NIGHT:
        {
            coolkitLightSetStaticSceneMode(p->mode, p->good_night.br, p->bright.cw);
        }
            break;
        case LIGHT_MODE_READ:
        {
            coolkitLightSetStaticSceneMode(p->mode, p->read.br, p->bright.cw);
        }
            break;
        case LIGHT_MODE_NIGHT_LIGHT:
        {
            coolkitLightSetStaticSceneMode(p->mode, p->night_light.br, p->bright.cw);
        }
            break;
        case LIGHT_MODE_WORK:
        {
            coolkitLightSetStaticSceneMode(p->mode, p->work.br, p->bright.cw);
        }
            break;
        case LIGHT_MODE_PARTY:
        {
            coolkitLightSetDynamicSceneMode(p->mode,
                                            p->party.br,
                                            p->party.r,
                                            p->party.g,
                                            p->party.b,
                                            p->party.tf,
                                            p->party.sp);
        }
            break;
        case LIGHT_MODE_LEISURE:
        {
            coolkitLightSetDynamicSceneMode(p->mode,
                                                p->leisure.br,
                                                p->leisure.r,
                                                p->leisure.g,
                                                p->leisure.b,
                                                p->leisure.tf,
                                                p->leisure.sp);
        }
            break;
        case LIGHT_MODE_SOFT:
        {
            coolkitLightSetDynamicSceneMode(p->mode,
                                            p->soft.br,
                                            p->soft.r,
                                            p->soft.g,
                                            p->soft.b,
                                            p->soft.tf,
                                            p->soft.sp);
        }
            break;
        case LIGHT_MODE_COLORFUL:
        {
            coolkitLightSetDynamicSceneMode(p->mode,
                                            p->colorful.br,
                                            p->colorful.r,
                                            p->colorful.g,
                                            p->colorful.b,
                                            p->colorful.tf,
                                            p->colorful.sp);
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

__exit:
    coolkitLightSetOnoff(p->on_off);
    coolkitLightGetState(&light_state_p);
}

static void colink_light_app_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_light_msg_t msg;
    int startup_sta = COLINK_LIGHT_STARTUP_ON;
    int r_len;

    if (ln_kv_has_key(DEVICE_COLINK_PLUG_STATUS))
    {
        ln_kv_get((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)(&startup_sta), sizeof(startup_sta), &r_len);
    }

    if (ERROR_CODE_SUCCESS == coolkitLghtInit(light_info_p))
    {
        log_printf("init ok\r\n");
        coolkitLightGetState(&light_state_p);
        log_printf("on_off %d\r\n", light_state_p.on_off);
        switch(startup_sta)
        {
            case COLINK_LIGHT_STARTUP_ON:
                light_state_p.on_off = true;
                break;
            case COLINK_LIGHT_STARTUP_OFF:
                light_state_p.on_off = false;
                break;
            case COLINK_LIGHT_STARTUP_STAY:
                break;
            case COLINK_LIGHT_STARTUP_TOGGLE:
                light_state_p.on_off = !light_state_p.on_off;
                break;
            default:
                break;
        }
        log_printf("startup_sta %d, on_off %d\r\n", startup_sta, light_state_p.on_off);
        coolkitLightSetOnoff(light_state_p.on_off);
    }

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&g_light_ctl_queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            Log_e("msg id %d", msg.id);
            switch (msg.id)
            {
                case COLINK_LIGHT_MSG_UPDATE:
                {
                    colink_light_update();
                }
                    break;

#if 0
                case COLINK_LIGHT_MSG_RHYTHM_IDENTIFY:
                {
                    coolkitLightSetHintEffect(LIGHT_EFFECT_IDENTIFY_DEVICE);
                }
                    break;

                case COLINK_LIGHT_MSG_RHYTHM:
                {
                    usrRhythmState *rhythm = (usrRhythmState *)msg.msg;
                    coolkitLightRhythmUpdate(rhythm->token, rhythm->rid, rhythm->cd);
                }
                    break;

                case COLINK_LIGHT_MSG_BLE_PAIR:
                {
                    if (!ln_kv_has_key(DEVICE_CONFIG_PARA))
                    {
                        Log_e("reset light to white cold");
                        coolkitLightSetWhiteMode(100, 100);
                        OS_MsDelay(50);
                    }
                    coolkitLightSetHintEffect(LIGHT_EFFECT_PAIRING_SLOW_FLASH);
                }
                    break;

                case COLINK_LIGHT_MSG_AP_PAIR:
                {
                    coolkitLightSetHintEffect(LIGHT_EFFECT_PAIRING_FLASH);
                }
                    break;

                case COLINK_LIGHT_MSG_PAIR_FAIL:
                    //OS_Delay(200);
                    //Log_e("COLINK_LIGHT_MSG_PAIR_FAIL");
                    coolkitLightSetWhiteMode(100, 0);
                    //coolkitLightGetState(&light_state_p);
                    break;

                case COLINK_LIGHT_MSG_PAIR_SUCCESS:
                    int startup_sta = COLINK_LIGHT_STARTUP_ON;
                    ln_kv_set((const char *)DEVICE_COLINK_LIGHT_STARTUP, (void *)(&startup_sta), sizeof(startup_sta));
                    coolkitLightSetWhiteMode(100, 0);
                    coolkitLightGetState(&light_state_p);
                    break;

                case COLINK_LIGHT_MSG_WIFI_CONN:
                case COLINK_LIGHT_MSG_CLOUD_CONN:
                    break;

                case COLINK_LIGHT_MSG_UPDATE_START:
                    //coolkitLightSetOnoff(0);
                    break;

                case COLINK_LIGHT_MSG_UPDATE_STOP:
                    //coolkitLightSetOnoff(light_state_p.on_off);
                    break;
                case COLINK_LIGHT_MSG_UPDATE_FINISH:
                    //coolkitLghtDeinit();
                    //coolkitLightSetOnoff(0);
                    break;

                case COLINK_LIGHT_MSG_FACTORY_ENTER:
                    coolkitLightEnterFactoryMode();
                    break;

                case COLINK_LIGHT_MSG_FACTORY_PROCESS1_AND_AGE:
                    coolkitLightStartFactoryProcess1AndAgingTest();
                    break;

                case COLINK_LIGHT_MSG_FACTORY_AGE_CONTINUE:
                    coolkitLightIsInAgingTest();
                    break;

                case COLINK_LIGHT_MSG_FACTORY_PROCESS2:
                    coolkitLightStartFactoryProcess2();
                    break;

                case COLINK_LIGHT_MSG_FACTORY_RSSI_LOW:
                    //coolkitLightSetHintEffect(LIGHT_EFFECT_RSSI_LOW);
                    coolkitLightAgeTestRssiLow();
                    break;

                /*case COLINK_LIGHT_MSG_FACTORY_AGE_STEP1:
                    coolkitLightIsInAgingTest();
                    break;
                case COLINK_LIGHT_MSG_FACTORY_AGE_STEP2:
                    coolkitLightIsInAgingTest();
                    break;
                case COLINK_LIGHT_MSG_FACTORY_AGE_STEP3:
                    coolkitLightIsInAgingTest();
                    break;
                case COLINK_LIGHT_MSG_FACTORY_AGE_FINISH:
                    coolkitLightIsInAgingTest();
                    break;*/
#endif
                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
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

void colink_light_state_hton(usrLightState *src, LightState *dst)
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

void colink_light_state_ntoh(LightState *src, usrLightState *dst)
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

LightState *colink_light_get_state(void)
{
    return &light_state_p;
}

unsigned char decrypt_data[512] = {0};
static void colink_light_rhythm_task(void *params)
{
    LN_UNUSED(params);
    uint8_t cnt = 0;
    uint8_t rhythm_onoff = 0;
    uint32_t rhythm_token = 0;
    uint8_t rhythm_rid = 0;

    OS_MsDelay(2000);
    log_printf("rhythm test start!\r\n");

    log_printf("Rhythmic target device recognition!\r\n");
    // path: /zeroconf/identify
    // Body: {"sequence":"1728723139033","deviceid":"10022b0bfb","selfApikey":"6c8fffc4-e090-4a45-a997-cc3b00446f1b","iv":"ODg5ODIzMTIwMTQ0NTA0Nw==","encrypt":true,"data":"YzQbYayznGiQDhPlhxBcBQ=="}
    log_printf("\n\n\n");
    memset(decrypt_data, 0 , 512);
    // factory lisence : Y 10022b0bfb 666af126-2b19-49cc-986a-6d42cf5a6b2e d0:27:03:cc:d7:c8 d0:27:03:cc:d7:c9 CK-BL602-IIC-ABC-04 136
    coolkitLightLanDecrypt("ODg5ODIzMTIwMTQ0NTA0Nw==", "YzQbYayznGiQDhPlhxBcBQ==", "666af126-2b19-49cc-986a-6d42cf5a6b2e", decrypt_data);
    log_printf("decrypt data : %s\n\n",  decrypt_data);
    // decrypt data : {"identify":1}

    // rhythm identify
    if (1) // "identify":1
    {
        coolkitLightRhythmIdentify();
    }
    OS_MsDelay(2000);



    log_printf("rhythm start!\r\n");
    // path: /zeroconf/rhythmMode
    // Body: {"sequence":"1728723152831","deviceid":"10022b0bfb","selfApikey":"6c8fffc4-e090-4a45-a997-cc3b00446f1b","iv":"MTg0NzQ4MDc5MjA3MDI4Nw==","encrypt":true,"data":"acLndF/QjTbl/FiAKl5kYtYycyvnZc8mOkgci3SzKbno0GNfMA5xVKOUX4QveMnMUtSO1morU9DiyLtpzyrz2O5MIgd9hhSnApyZMOjv9hZcwJcGb2NFd5PQApNio5tm"}
    log_printf("\n\n\n");
    memset(decrypt_data, 0 , 512);
    // factory lisence : Y 10022b0bfb 666af126-2b19-49cc-986a-6d42cf5a6b2e d0:27:03:cc:d7:c8 d0:27:03:cc:d7:c9 CK-BL602-IIC-ABC-04 136
    coolkitLightLanDecrypt("MTg0NzQ4MDc5MjA3MDI4Nw==", "acLndF/QjTbl/FiAKl5kYtYycyvnZc8mOkgci3SzKbno0GNfMA5xVKOUX4QveMnMUtSO1morU9DiyLtpzyrz2O5MIgd9hhSnApyZMOjv9hZcwJcGb2NFd5PQApNio5tm", 
                            "666af126-2b19-49cc-986a-6d42cf5a6b2e", decrypt_data);
    log_printf("decrypt data : %s\n",  decrypt_data);
    // decrypt data : {"rhythm":1,"cm":"xyYL","rid":1,"token":1535674411,"ip":"255.255.255.255","port":8082}

    // "rhythm":1
    coolkitLightRhythmStart(1535674411, 1);



    // UDP received rhythm tone color command
    // {"token":1535674411,"seq":45,"rd":[{"rid":1,"cd":[3089,5929,7258,85],"isSuccessStart":true}]}
    uint16_t cd[][4] = {
        {6401, 3300, 2126, 1023},
        {6114, 3527, 2482, 500},
        {6114, 3527, 2482, 10},
        {6114, 3527, 2482, 200},
        {6114, 3527, 2482, 400},
        {6114, 3527, 2482, 700},
        {6114, 3527, 2482, 100},
        {5442, 4061, 3644, 500},
        {4193, 5053, 9278, 1023},
        {3747, 5407, 8260, 100},
        {3350, 5722, 7603, 345},
        {3089, 5929, 7258, 85}
    };

    uint8_t udp_seq[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    uint8_t last_seq = 0xff;

    while (1)
    {
        if (last_seq != udp_seq[cnt])
        {
            log_printf("rhythm param update!\r\n");
            
            last_seq = udp_seq[cnt];
            /**< The token parameter and rid passed by the rhythmic update interface must be the same as that passed by the open interface; otherwise, the command is discarded. */
            coolkitLightRhythmUpdate(1535674411, 1, cd[cnt]);
            cnt ++;
            if (cnt >= (sizeof(cd) / sizeof(cd[0])))
            {
                cnt = 0;
                if (cnt == 0)
                {
                    coolkitLightRhythmStateGet(&rhythm_onoff, &rhythm_token, &rhythm_rid);
                    log_printf("rhythm status : \nonoff: %d\ntoken: %d\nrid: %d!\r\n", rhythm_onoff, rhythm_token, rhythm_rid);

                    // "rhythm":0
                    coolkitLightRhythmStop();
                }
            }
        }
        else
        {
            cnt ++;
        }

        OS_MsDelay(1000);
    }
}

static void colink_light_hw_int_cfg_init(void)
{
    if(-1 != g_hw_int_cfg_arr[int_type_pair_onoff_count].value)
        g_match_change_thed_times = g_hw_int_cfg_arr[int_type_pair_onoff_count].value;
    LOG(LOG_LVL_INFO, "pair_onoff_count %d\r\n", g_match_change_thed_times);

    if(-1 != g_hw_int_cfg_arr[int_type_pair_timeout].value)
        colink_match_timeout = g_hw_int_cfg_arr[int_type_pair_timeout].value * 60;
    LOG(LOG_LVL_INFO, "pair_timeout %d\r\n", colink_match_timeout);

    if(-1 != g_hw_int_cfg_arr[int_type_current_cw].value)
        light_info_p.current.cw = g_hw_int_cfg_arr[int_type_current_cw].value;
    LOG(LOG_LVL_INFO, "current_cw %d\r\n", light_info_p.current.cw);

    if(-1 != g_hw_int_cfg_arr[int_type_current_rgb].value)
        light_info_p.current.rgb = g_hw_int_cfg_arr[int_type_current_rgb].value;
    LOG(LOG_LVL_INFO, "current_rgb %d\r\n", light_info_p.current.rgb);

    if(-1 != g_hw_int_cfg_arr[int_type_white_balance_r].value)
        light_info_p.white_balance.r = g_hw_int_cfg_arr[int_type_white_balance_r].value;
    LOG(LOG_LVL_INFO, "white_balance_r %d\r\n", light_info_p.white_balance.r);

    if(-1 != g_hw_int_cfg_arr[int_type_white_balance_g].value)
        light_info_p.white_balance.g = g_hw_int_cfg_arr[int_type_white_balance_g].value;
    LOG(LOG_LVL_INFO, "white_balance_g %d\r\n", light_info_p.white_balance.g);

    if(-1 != g_hw_int_cfg_arr[int_type_white_balance_b].value)
        light_info_p.white_balance.b = g_hw_int_cfg_arr[int_type_white_balance_b].value;
    LOG(LOG_LVL_INFO, "white_balance_b %d\r\n", light_info_p.white_balance.b);

    if(-1 != g_hw_int_cfg_arr[int_type_low_br].value)
        light_info_p.low_br = g_hw_int_cfg_arr[int_type_low_br].value;
    LOG(LOG_LVL_INFO, "low_br %d\r\n", light_info_p.low_br);

    if(-1 != g_hw_int_cfg_arr[int_type_max_br_cw].value)
        light_info_p.max_br.cw = g_hw_int_cfg_arr[int_type_max_br_cw].value;
    LOG(LOG_LVL_INFO, "max_br_cw %d\r\n", light_info_p.max_br.cw);

    if(-1 != g_hw_int_cfg_arr[int_type_max_br_rgb].value)
        light_info_p.max_br.rgb = g_hw_int_cfg_arr[int_type_max_br_rgb].value;
    LOG(LOG_LVL_INFO, "max_br_rgb %d\r\n", light_info_p.max_br.rgb);

    if(-1 != g_hw_int_cfg_arr[int_type_power_cw].value)
        light_info_p.power_cw = g_hw_int_cfg_arr[int_type_power_cw].value;
    LOG(LOG_LVL_INFO, "power_cw %d\r\n", light_info_p.power_cw);

    if(-1 != g_hw_int_cfg_arr[int_type_power_rgb].value)
        light_info_p.power_rgb = g_hw_int_cfg_arr[int_type_power_rgb].value;
    LOG(LOG_LVL_INFO, "power_rgb %d\r\n", light_info_p.power_rgb);

    if(-1 != g_hw_int_cfg_arr[int_type_change_time].value)
        light_info_p.change_time = g_hw_int_cfg_arr[int_type_change_time].value;
    LOG(LOG_LVL_INFO, "change_time %d\r\n", light_info_p.change_time);

    if(-1 != g_hw_int_cfg_arr[int_type_slowly_on_time].value)
        light_info_p.slowly_on_time = g_hw_int_cfg_arr[int_type_slowly_on_time].value;
    LOG(LOG_LVL_INFO, "slowly_on_time %d\r\n", light_info_p.slowly_on_time);

    if(-1 != g_hw_int_cfg_arr[int_type_slowly_off_time].value)
        light_info_p.slowly_off_time = g_hw_int_cfg_arr[int_type_slowly_off_time].value;
    LOG(LOG_LVL_INFO, "slowly_off_time %d\r\n", light_info_p.slowly_off_time);
}

static int conlink_light_hw_cfg_parse(char *data)
{
    int ret = -1;
    cJSON *json_root = NULL;
    cJSON *dev_type = NULL;
    cJSON *ch_cfg = NULL;
    cJSON *ch_num = NULL;
    cJSON *iic_cfg = NULL;
    cJSON *pwm_cfg = NULL;
    cJSON *int_cfg = NULL;

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        goto __exit;
    }

    dev_type    = cJSON_GetObjectItem(json_root, "dev_type");
    ch_cfg      = cJSON_GetObjectItem(json_root, "ch_cfg");
    iic_cfg     = cJSON_GetObjectItem(json_root, "iic_cfg");
    pwm_cfg     = cJSON_GetObjectItem(json_root, "pwm_cfg");

    if (!dev_type || !ch_cfg)
    {
        goto __exit;
    }

    if(0 == colinkStrcmp(dev_type->valuestring, "IIC"))
    {
        light_info_p.driver_mode = DEVICE_DRIVER_IIC_BP5758D;
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "PWM"))
    {
        light_info_p.driver_mode = DEVICE_DRIVER_PWM_05;
    }
    else
    {
        LOG(LOG_LVL_INFO, "parse mode failed\r\n");
        goto __exit;
    }

    for(int i=0; i<DEVICE_CHANNEL_NUM_MAX; i++)
    {
        char item[10];
        memset(item, 0, 10);
        sprintf(item, "ch_%d", i);

        ch_num = cJSON_GetObjectItem(ch_cfg, item);
        if (!ch_num)
        {
            LOG(LOG_LVL_INFO, "parse ch %d failed\r\n", i);
            goto __exit;
        }
        light_info_p.output_chl[i] = ch_num->valuestring[0];
    }

    if(pwm_cfg)
    {
        g_pwm_hw_cfg.ext_cfg_en = 1;
        for(int i=0; i<DEVICE_CHANNEL_NUM_MAX; i++)
        {
            cJSON *pin = NULL;
            cJSON *freq = NULL;
            char item[10];
            memset(item, 0, 10);
            sprintf(item, "pwm%d", i);

            ch_num  = cJSON_GetObjectItem(pwm_cfg, item);
            pin     = cJSON_GetObjectItem(ch_num, "pin");
            freq    = cJSON_GetObjectItem(ch_num, "freq");
            if (!ch_num)
            {
                LOG(LOG_LVL_INFO, "parse ch %d failed\r\n", i);
                g_pwm_hw_cfg.ext_cfg_en = 0;
                break;
            }
            if(pin->valuestring[0] == 'A')
                g_pwm_hw_cfg.pin[i] = atoi(&pin->valuestring[1]);
            else if(pin->valuestring[0] == 'B')
                g_pwm_hw_cfg.pin[i] = atoi(&pin->valuestring[1]) + 15;
            if(g_pwm_hw_cfg.pin[i] < 0 || g_pwm_hw_cfg.pin[i] > 31)
            {
                g_pwm_hw_cfg.ext_cfg_en = 0;
                break;
            }
            g_pwm_hw_cfg.freq[i] = freq->valueint;
            if(g_pwm_hw_cfg.freq[i] < 1000 || g_pwm_hw_cfg.freq[i] > 16000)
            {
                g_pwm_hw_cfg.ext_cfg_en = 0;
                break;
            }
            LOG(LOG_LVL_INFO, "pwm_cfg ch%d pin%d, freq %d\r\n", i, g_pwm_hw_cfg.pin[i], g_pwm_hw_cfg.freq[i]);
        }
    }

    if(g_pwm_hw_cfg.ext_cfg_en)
    {
        for(int j=0;j< DEVICE_CHANNEL_NUM_MAX;j++)
        {
            if(light_info_p.output_chl[j] == 'C')
                light_info_p.pwm_freq.cw = g_pwm_hw_cfg.freq[j];
            if(light_info_p.output_chl[j] == 'R')
                light_info_p.pwm_freq.rgb = g_pwm_hw_cfg.freq[j];
        }
    }

    if(iic_cfg)
    {
        cJSON *sda = NULL;
        cJSON *scl = NULL;
        g_iic_hw_cfg.ext_cfg_en = 1;
        scl     = cJSON_GetObjectItem(iic_cfg, "scl");
        sda     = cJSON_GetObjectItem(iic_cfg, "sda");

        if(scl->valuestring[0] == 'A')
            g_iic_hw_cfg.pin_scl = atoi(&scl->valuestring[1]);
        else if(scl->valuestring[0] == 'B')
            g_iic_hw_cfg.pin_scl = atoi(&scl->valuestring[1]) + 15;
        if(g_iic_hw_cfg.pin_scl < 0 || g_iic_hw_cfg.pin_scl > 31)
        {
            g_iic_hw_cfg.ext_cfg_en = 0;
        }

        if(sda->valuestring[0] == 'A')
            g_iic_hw_cfg.pin_sda = atoi(&sda->valuestring[1]);
        else if(sda->valuestring[0] == 'B')
            g_iic_hw_cfg.pin_sda = atoi(&sda->valuestring[1]) + 15;
        if(g_iic_hw_cfg.pin_sda < 0 || g_iic_hw_cfg.pin_sda > 31)
        {
            g_iic_hw_cfg.ext_cfg_en = 0;
        }
        LOG(LOG_LVL_INFO, "iic_cfg scl pin%d,sda pin%d\r\n", g_iic_hw_cfg.pin_scl, g_iic_hw_cfg.pin_sda);
    }

    for(int k=0;k<int_type_max;k++)
    {
        int_cfg =  cJSON_GetObjectItem(json_root, g_hw_int_cfg_arr[k].key);

        if(int_cfg)
        {
            if(int_cfg->valueint > 0)
                g_hw_int_cfg_arr[k].value = int_cfg->valueint;
        }
    }
    colink_light_hw_int_cfg_init();

    ret = 0;
__exit:
    cJSON_Delete(json_root);

    return ret;
}

static int colink_light_hw_cfg_init(void)
{
    uint8_t ch_cfg_arr[6] = {0};
    uint8_t drv_mode = 0;
    char *cfg = OS_Malloc(COLINK_LIGHT_CFG_LEN);
    char *cfg_end_flag = NULL;

    if (cfg == NULL)
    {
        return -1;
    }
    memset(cfg, 0, COLINK_LIGHT_CFG_LEN);
#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
    hal_flash_read_by_cache(COLINK_LIGHT_CFG_FLASH_ADDRESS, COLINK_LIGHT_CFG_LEN, cfg);
#else
    hal_flash_read(COLINK_LIGHT_CFG_FLASH_ADDRESS, COLINK_LIGHT_CFG_LEN, cfg);
#endif

    cfg[COLINK_LIGHT_CFG_LEN-1] = '\0';
    //LOG(LOG_LVL_INFO, "light_hw_cfg:\r\n%s\r\n" , cfg);

    if(strlen(cfg))
    {
        memset(ch_cfg_arr, 0, 6);
        if(0 == conlink_light_hw_cfg_parse(cfg))
        {
#if 1
            LOG(LOG_LVL_INFO, "read light config ok\r\n");
#else
            light_info_p.driver_mode = drv_mode;
            memcpy(light_info_p.output_chl, ch_cfg_arr, DEVICE_CHANNEL_NUM_MAX);
            LOG(LOG_LVL_INFO, "light_hw_cfg:%d,%s\r\n" , drv_mode, ch_cfg_arr);
            if(g_pwm_hw_cfg.ext_cfg_en)
            {
                for(int i=0;i< DEVICE_CHANNEL_NUM_MAX;i++)
                {
                    if(light_info_p.output_chl[i] == 'C')
                        light_info_p.pwm_freq.cw = g_pwm_hw_cfg.freq[i];
                    if(light_info_p.output_chl[i] == 'R')
                        light_info_p.pwm_freq.rgb = g_pwm_hw_cfg.freq[i];
                }
            }
#endif
        }
        else
        {
            LOG(LOG_LVL_INFO, "read light config err\r\n");
        }
    }

    OS_Free(cfg);

    return 0;
}

int colink_light_control_init(void)
{
    colink_light_hw_cfg_init();
    if(OS_OK != OS_ThreadCreate(&g_light_ctl_thread, "ColinkLe", colink_light_app_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 6 * 1024))
    {
        LN_ASSERT(1);
    }
    if(OS_OK != OS_QueueCreate(&g_light_ctl_queue, 64, sizeof(colink_light_msg_t)))
    {
        LN_ASSERT(1);
    }
    /*if(OS_OK != OS_ThreadCreate(&g_thread_rhythm, "ColinkLightRhythm", colink_light_rhythm_task, NULL, OS_PRIORITY_BELOW_NORMAL, 2 * 1024)) {
        LN_ASSERT(1);
    }*/

    return 0;
}

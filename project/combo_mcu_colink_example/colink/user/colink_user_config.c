#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv_api.h"
#include "hal/hal_flash.h"
#include "flash_partition_table.h"

#include "json/cJSON.h"
#include "colink_user_config.h"
#include "colink_define.h"

#define COLINK_USR_CFG_SIZE                   (4 * 1024)
#define COLINK_USR_CFG_LEN                    (2048)


static colink_usr_config g_colink_usr_cfg;

static gpio_config_t g_key_cfg_arr = {
    GPIOA_BASE,    GPIO_PIN_10
};

static gpio_config_t g_key_mps_cfg_arr = {
    GPIOA_BASE,    GPIO_PIN_7
};

static gpio_config_t g_led_cfg_arr = {
    GPIOA_BASE,    GPIO_PIN_6
};

static gpio_config_t g_led_mps_cfg_arr = {
    GPIOA_BASE,    GPIO_PIN_6
};

static gpio_config_t g_mps_cfg_arr[COLINK_MPS_PIN_MAX] = {
    {GPIOB_BASE,    GPIO_PIN_4},
    {GPIOB_BASE,    GPIO_PIN_5},
    {GPIOB_BASE,    GPIO_PIN_6},
};

static gpio_config_t g_sw_outlet_cfg_arr[MAX_PLUG_OUTLET_NUM] = {
    {COLINK_SW1_PORT,    COLINK_SW1_PIN},
    {COLINK_SW2_PORT,    COLINK_SW2_PIN},
    {COLINK_SW3_PORT,    COLINK_SW3_PIN},
    {COLINK_SW4_PORT,    COLINK_SW4_PIN},
};

static gpio_config_t g_plug_outlet_cfg_arr[MAX_PLUG_OUTLET_NUM] = {
    {COLINK_RELAY1_PORT,    COLINK_RELAY1_PIN},
    {COLINK_RELAY2_PORT,    COLINK_RELAY2_PIN},
    {COLINK_RELAY3_PORT,    COLINK_RELAY3_PIN},
    {COLINK_RELAY4_PORT,    COLINK_RELAY4_PIN},
};

static gpio_config_t g_plug_mps_outlet_cfg_arr[MAX_PLUG_OUTLET_NUM] = {
    {GPIOB_BASE,    GPIO_PIN_3},
    {COLINK_RELAY2_PORT,    COLINK_RELAY2_PIN},
    {COLINK_RELAY3_PORT,    COLINK_RELAY3_PIN},
    {COLINK_RELAY4_PORT,    COLINK_RELAY4_PIN},
};


static int str_to_iocfg(char *val_str, gpio_config_t *cfg)
{
    int pin_num = -1;
    if(!strlen(val_str))
        return -1;

    if(val_str[0] == 'A' || val_str[0] == 'a')
        cfg->port = GPIOA_BASE;
    else if(val_str[0] == 'B' || val_str[0] == 'b')
        cfg->port = GPIOB_BASE;
    else
        return -1;

    pin_num = atoi(&val_str[1]);
    if(pin_num < 0 || pin_num > 15)
        return -1;
    else
        cfg->pin = GPIO_PIN_0 << (pin_num);

    LOG(LOG_LVL_INFO, "%d,%04x\r\n" ,(GPIOA_BASE == cfg->port) ? 0:1, cfg->pin);

    return 0;
}

int conlin_usr_cfg_parse(char *data)
{
    int ret = -1;
    cJSON *json_root = NULL;
    cJSON *dev_type = NULL;
    cJSON *relay = NULL;
    cJSON *backlight = NULL;
    int relay_count = 0;
    cJSON *item = NULL;
    cJSON *io_act_lvl = NULL;
    cJSON *sw = NULL;

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        goto __exit;
    }

    dev_type    = cJSON_GetObjectItem(json_root, "dev_type");

    if (!dev_type)
    {
        goto __exit;
    }

    item         = cJSON_GetObjectItem(json_root, "key");
    if(item) {
        cJSON *io_act_lvl = NULL;
        LOG(LOG_LVL_INFO, "key val %s\r\n" , item->valuestring);
        if(str_to_iocfg(item->valuestring, &g_colink_usr_cfg.key))
            g_colink_usr_cfg.key_en = 0;
        else
            g_colink_usr_cfg.key_en = 1;

        io_act_lvl       = cJSON_GetObjectItem(json_root, "key_act_lvl");
        if(io_act_lvl)
            g_colink_usr_cfg.key_act_lvl = io_act_lvl->valueint;
    }

    item         = cJSON_GetObjectItem(json_root, "led");
    if(item) {
        cJSON *led_mode = NULL;
        LOG(LOG_LVL_INFO, "led val %s\r\n" , item->valuestring);
        if(str_to_iocfg(item->valuestring, &g_colink_usr_cfg.led))
                g_colink_usr_cfg.led_en = 0;
            else
                g_colink_usr_cfg.led_en = 1;

        led_mode = cJSON_GetObjectItem(json_root, "led_mode");
        if(led_mode)
            g_colink_usr_cfg.led_mode = led_mode->valueint;
        LOG(LOG_LVL_INFO, "led mode %d\r\n" , g_colink_usr_cfg.led_mode);

        io_act_lvl       = cJSON_GetObjectItem(json_root, "led_act_lvl");
        if(io_act_lvl)
            g_colink_usr_cfg.led_act_lvl = io_act_lvl->valueint;
    }

    item = cJSON_GetObjectItem(json_root, "rst_pwr_on_cnt");
    if(item) {
        g_colink_usr_cfg.dev_rst_pwr_on_cnt = item->valueint;
    }

    item = cJSON_GetObjectItem(json_root, "click_tm");
    if(item) {
        g_colink_usr_cfg.click_timeout = item->valueint;
    }

    item = cJSON_GetObjectItem(json_root, "l_press_tm");
    if(item) {
        g_colink_usr_cfg.long_press_tm = item->valueint;
    }

    item = cJSON_GetObjectItem(json_root, "mutli_click");
    if(item) {
        g_colink_usr_cfg.mutli_click_count = item->valueint;
    }

    relay       = cJSON_GetObjectItem(json_root, "relay");
    if(relay) {
        relay_count = cJSON_GetArraySize(relay);
        g_colink_usr_cfg.relay_num = relay_count;
        LOG(LOG_LVL_INFO, "relay num %d\r\n" , relay_count);
        for(int i=0;i<relay_count;i++) {
            item = cJSON_GetArrayItem(relay, i);
            if (cJSON_IsString(item)) {
                if(str_to_iocfg(item->valuestring, &g_colink_usr_cfg.relay[i]))
                    goto __exit;
            }
        }

        io_act_lvl       = cJSON_GetObjectItem(json_root, "relay_act_lvl");
        if(io_act_lvl)
            g_colink_usr_cfg.relay_act_lvl = io_act_lvl->valueint;
        else
            g_colink_usr_cfg.relay_act_lvl = 1;
    }

    item = cJSON_GetObjectItem(json_root, "remote_type");
    if(item) {
        g_colink_usr_cfg.remote_ctl_type = item->valueint;
        if(COLINK_REMOTE_TYPE_RF433 == g_colink_usr_cfg.remote_ctl_type) {
            item = cJSON_GetObjectItem(json_root, "rf433");
            if(!item || str_to_iocfg(item->valuestring, &g_colink_usr_cfg.rf433)) {
                g_colink_usr_cfg.remote_ctl_type = 0;
            } else {
                item = cJSON_GetObjectItem(json_root, "rf433_freq");
                if(item)
                    g_colink_usr_cfg.rf433_freq = item->valueint;
            }
            LOG(LOG_LVL_INFO, "rf433_freq %d\r\n" , g_colink_usr_cfg.rf433_freq);
        } else if(COLINK_REMOTE_TYPE_BLE == g_colink_usr_cfg.remote_ctl_type){
            cJSON *ble_wnd = NULL;
            cJSON *ble_intv = NULL;
            ble_intv = cJSON_GetObjectItem(json_root, "ble_scan_intv");
            if(ble_intv)
                g_colink_usr_cfg.ble_scan_intv = ble_intv->valueint;
            ble_wnd = cJSON_GetObjectItem(json_root, "ble_scan_wnd");
            if(ble_wnd)
                g_colink_usr_cfg.ble_scan_wnd = ble_wnd->valueint;
            LOG(LOG_LVL_INFO, "intv %d, wnd %d\r\n" , g_colink_usr_cfg.ble_scan_intv, g_colink_usr_cfg.ble_scan_wnd);
        }
        LOG(LOG_LVL_INFO, "remote type %d\r\n" , g_colink_usr_cfg.remote_ctl_type);
    }

    if(0 == colinkStrcmp(dev_type->valuestring, "MPS"))
    {
        cJSON *cf1 = NULL;
        cJSON *sel = NULL;
        cJSON *cf = NULL;
        g_colink_usr_cfg.type = COLINK_DEV_TYPE_MPS;
        cf  = cJSON_GetObjectItem(json_root, "cf");
        cf1 = cJSON_GetObjectItem(json_root, "cf1");
        sel = cJSON_GetObjectItem(json_root, "sel");
        if(sel && cf1 && cf) {
            LOG(LOG_LVL_INFO, "cf %s,cf1 %s,sel %s\r\n" , cf->valuestring, cf1->valuestring, sel->valuestring);
            if(str_to_iocfg(cf->valuestring, &g_colink_usr_cfg.mps[COLINK_MPS_PIN_CF]))
                goto __exit;
            if(str_to_iocfg(cf1->valuestring, &g_colink_usr_cfg.mps[COLINK_MPS_PIN_CF1]))
                goto __exit;
            if(str_to_iocfg(sel->valuestring, &g_colink_usr_cfg.mps[COLINK_MPS_PIN_SEL]))
                goto __exit;
        }
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "PS"))
    {
        sw = cJSON_GetObjectItem(json_root, "switch");
        uint8_t arr_count = 0;
        g_colink_usr_cfg.type = COLINK_DEV_TYPE_PS;
        if(sw) {
            arr_count = cJSON_GetArraySize(sw);
            g_colink_usr_cfg.switch_num = 0;
            for(int i=0;i<arr_count;i++) {
                item = cJSON_GetArrayItem(sw, i);
                if (cJSON_IsString(item)) {
                    if(!str_to_iocfg(item->valuestring, &g_colink_usr_cfg.sw[i]))
                        g_colink_usr_cfg.switch_num++;
                        //goto __exit;
                }
            }
        }
        io_act_lvl       = cJSON_GetObjectItem(json_root, "sw_act_lvl");
        if(io_act_lvl)
            g_colink_usr_cfg.sw_act_lvl = io_act_lvl->valueint;

        LOG(LOG_LVL_INFO, "switch num %d\r\n" , g_colink_usr_cfg.switch_num);
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "SW_ONOFF"))
    {
        cJSON *sw_type = NULL;
        sw = cJSON_GetObjectItem(json_root, "switch");
        sw_type = cJSON_GetObjectItem(json_root, "sw_type");
        backlight = cJSON_GetObjectItem(json_root, "backlight");
        uint8_t arr_count = 0;
        g_colink_usr_cfg.type = COLINK_DEV_TYPE_SW_ONOFF;
        if(sw_type) {
            g_colink_usr_cfg.btn_type = sw_type->valueint;
        }
        LOG(LOG_LVL_INFO, "btn_type %d\r\n" , g_colink_usr_cfg.btn_type);
        if(sw) {
            arr_count = cJSON_GetArraySize(sw);
            g_colink_usr_cfg.switch_num = 0;
            for(int i=0;i<arr_count;i++) {
                item = cJSON_GetArrayItem(sw, i);
                if (cJSON_IsString(item)) {
                    if(!str_to_iocfg(item->valuestring, &g_colink_usr_cfg.sw[i]))
                        g_colink_usr_cfg.switch_num++;
                        //goto __exit;
                }
            }
        }

        if(backlight && !str_to_iocfg(backlight->valuestring, &g_colink_usr_cfg.backlight))
            g_colink_usr_cfg.backlight_en = 1;

        io_act_lvl       = cJSON_GetObjectItem(json_root, "sw_act_lvl");
        if(io_act_lvl)
            g_colink_usr_cfg.sw_act_lvl = io_act_lvl->valueint;

        io_act_lvl       = cJSON_GetObjectItem(json_root, "bkl_act_lvl");
        if(io_act_lvl)
            g_colink_usr_cfg.bkl_act_lvl = io_act_lvl->valueint;

        LOG(LOG_LVL_INFO, "switch num %d,backlight_en %d\r\n" , g_colink_usr_cfg.switch_num, g_colink_usr_cfg.backlight_en);
    }
    else
    {
        LOG(LOG_LVL_INFO, "parse mode failed\r\n");
        goto __exit;
    }

    //g_colink_usr_cfg.has = 1;

    ret = 0;
__exit:
    cJSON_Delete(json_root);

    return ret;
}

colink_usr_config *get_colink_usr_cfg(void)
{
    return &g_colink_usr_cfg;
}

uint8_t gpio_to_pin_num(gpio_config_t *pio_cfg)
{
    uint8_t pin_num = 0;
    uint8_t port_num = (GPIOA_BASE == pio_cfg->port) ? 0 : 1;
    for(int i=0;i<15;i++) {
        if(pio_cfg->pin & (1ul << i)) {
            pin_num = i;
            break;
        }
    }

    return port_num*10 + pin_num;
}

void colink_set_pio_func_en(uint8_t en, uint8_t act, gpio_config_t *pio_cfg)
{
    if(!pio_cfg)
        return ;
    if((en && act) || (!en && !act))
        hal_gpio_pin_set(pio_cfg->port, pio_cfg->pin);
    else
        hal_gpio_pin_reset(pio_cfg->port, pio_cfg->pin);
}

//提前初始化pio，防止继电器抖动
static void colink_usr_pre_init(void)
{
    gpio_config_t *relay = g_colink_usr_cfg.relay;
    gpio_config_t *led = &g_colink_usr_cfg.led;

    LOG(LOG_LVL_INFO, "colink_usr_pre_init\r\n");

    //1. led display io init
    gpio_init_t_def gpio_init;
    for(int i=0;i<g_colink_usr_cfg.relay_num;i++) {
        memset(&gpio_init, 0, sizeof(gpio_init));
        gpio_init.dir   = GPIO_OUTPUT;
        gpio_init.speed = GPIO_NORMAL_SPEED;
        gpio_init.mode  = GPIO_MODE_DIGITAL;
        gpio_init.pull  = GPIO_PULL_DOWN;
        gpio_init.pin   = relay[i].pin;
        hal_gpio_init(relay[i].port, &gpio_init);
        //hal_gpio_pin_set(plug_outlet_config_arr[i].port,plug_outlet_config_arr[i].pin);
    }

    memset(&gpio_init, 0, sizeof(gpio_init));
    gpio_init.dir   = GPIO_OUTPUT;
    gpio_init.speed = GPIO_NORMAL_SPEED;
    gpio_init.mode  = GPIO_MODE_DIGITAL;
    gpio_init.pull  = GPIO_PULL_UP;
    gpio_init.pin   = led->pin;
    hal_gpio_init(led->port, &gpio_init);
}

int colink_usr_cfg_init(void)
{
    char *cfg = OS_Malloc(COLINK_USR_CFG_LEN);
    char *end = NULL;

    if (cfg == NULL)
    {
        return -1;
    }
    cJSON_Hooks hooks = { pvPortMalloc, vPortFree };
    cJSON_InitHooks(&hooks);

    memset(&g_colink_usr_cfg, 0, sizeof(g_colink_usr_cfg));
    memset(cfg, 0, COLINK_USR_CFG_LEN);

#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
    hal_flash_read_by_cache(COLINK_USR_CFG_FLASH_ADDRESS, COLINK_USR_CFG_LEN, cfg);
#else
    hal_flash_read(COLINK_USR_CFG_FLASH_ADDRESS, COLINK_USR_CFG_LEN, cfg);
#endif

    //cfg[COLINK_USR_CFG_LEN-1] = '\0';
    //LOG(LOG_LVL_INFO, "light_hw_cfg:\r\n%s\r\n" , cfg);
    end = strstr(cfg, "usr_cfg_end");
    if(end)
        end[0] = '\0';
    LOG(LOG_LVL_DEBUG, "usr_hw_cfg:\r\n%s\r\n" , cfg);

    int cfg_parse_ok = 0;
    if(strlen(cfg))
    {
        if(0 == conlin_usr_cfg_parse(cfg))
        {
            cfg_parse_ok = 1;
            LOG(LOG_LVL_INFO, "read usrcfg success\r\n");
        }
    }

    //配置为空或解析失败:清除可能的半解析残留,按UIID回退到默认硬件配置
    if(!cfg_parse_ok)
    {
        size_t r_len = 0;
        int uiid = 0;
        memset(&g_colink_usr_cfg, 0, sizeof(g_colink_usr_cfg));

        ln_kv_get((const char *)DEVICE_COLINK_UIID, (void *)(&uiid), sizeof(int), &r_len);

        LOG(LOG_LVL_INFO, "uiid %d\r\n", uiid);

        if(182 == uiid) {
                memcpy(&g_colink_usr_cfg.key, &g_key_mps_cfg_arr, sizeof(gpio_config_t));
                memcpy(&g_colink_usr_cfg.led, &g_led_mps_cfg_arr, sizeof(gpio_config_t));
                memcpy(g_colink_usr_cfg.mps, g_mps_cfg_arr, sizeof(gpio_config_t)*COLINK_MPS_PIN_MAX);
                //memcpy(g_colink_usr_cfg.sw, g_sw_outlet_cfg_arr, sizeof(gpio_config_t)*MAX_PLUG_OUTLET_NUM);
                memcpy(g_colink_usr_cfg.relay, g_plug_mps_outlet_cfg_arr, sizeof(gpio_config_t)*MAX_PLUG_OUTLET_NUM);

                g_colink_usr_cfg.type = COLINK_DEV_TYPE_MPS;
                g_colink_usr_cfg.key_en = 1;
                g_colink_usr_cfg.led_en = 1;
                g_colink_usr_cfg.switch_num = 0;
                g_colink_usr_cfg.relay_num = 1;
                g_colink_usr_cfg.relay_act_lvl = 1;
            } else if (138 == uiid) {
                memcpy(&g_colink_usr_cfg.key, &g_key_cfg_arr, sizeof(gpio_config_t));
                memcpy(&g_colink_usr_cfg.led, &g_led_cfg_arr, sizeof(gpio_config_t));
                //memcpy(g_colink_usr_cfg.mps, g_mps_cfg_arr, sizeof(gpio_config_t)*COLINK_MPS_PIN_MAX);
                //memcpy(g_colink_usr_cfg.sw, g_sw_outlet_cfg_arr, sizeof(gpio_config_t)*MAX_PLUG_OUTLET_NUM);
                memcpy(g_colink_usr_cfg.relay, g_plug_outlet_cfg_arr, sizeof(gpio_config_t)*MAX_PLUG_OUTLET_NUM);

                g_colink_usr_cfg.type = COLINK_DEV_TYPE_PS;
                g_colink_usr_cfg.key_en = 1;
                g_colink_usr_cfg.led_en = 1;
                g_colink_usr_cfg.switch_num = 0;
                g_colink_usr_cfg.relay_num = 1;
                g_colink_usr_cfg.relay_act_lvl = 1;
            } else {
                //未知/缺失UIID:配置保持全零,继电器/按键/LED均不初始化,必须显式暴露出来
                LOG(LOG_LVL_ERROR, "no usrcfg & unknown uiid %d, hw cfg is empty!\r\n", uiid);
            }
            LOG(LOG_LVL_INFO, "read usrcfg fail\r\n");
        }

    colink_usr_pre_init();

    OS_Free(cfg);

    return 0;
}




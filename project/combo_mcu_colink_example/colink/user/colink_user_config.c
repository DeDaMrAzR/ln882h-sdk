#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "flash_partition_table.h"

#include "json/cJSON.h"
#include "colink_user_config.h"
#include "colink_define.h"
#include "colink_sysadapter.h"

#define COLINK_USR_CFG_SIZE                   (4 * 1024)
#define COLINK_USR_CFG_LEN                    (2048)


static colink_usr_config g_colink_usr_cfg;


static uint8_t g_default_output_chl[DEVICE_CHANNEL_NUM_MAX] = {
    'B', 'G', 'R', 'W', 'C'
};

static colink_pwm_cfg_t g_default_pwm_cfg[DEVICE_CHANNEL_NUM_MAX] = {
    {8000, {GPIOA_BASE, GPIO_PIN_1}},
    {8000, {GPIOA_BASE, GPIO_PIN_4}},
    {8000, {GPIOA_BASE, GPIO_PIN_5}},
    {8000, {GPIOA_BASE, GPIO_PIN_6}},
    {8000, {GPIOA_BASE, GPIO_PIN_7}},
};

static colink_iic_cfg_t g_default_iic_cfg = {
    .scl = {GPIOA_BASE, GPIO_PIN_6},
    .sda = {GPIOA_BASE, GPIO_PIN_5},
};

static int g_default_int_cfg[int_type_max] = {
    3, 3, 25, 14, 100, 100, 100 ,5, 100, 100, 100, 100, 100, 100, 100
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
char *g_hw_int_cfg_arr[int_type_max] = {
    "pair_onoff_count",
    "pair_timeout",
    "current_cw",
    "current_rgb",
    "white_balance_r",
    "white_balance_g",
    "white_balance_b",
    "low_br",
    "max_br_cw",
    "max_br_rgb",
    "power_cw",
    "power_rgb",
    "change_time",
    "slowly_on_time",
    "slowly_off_time",
};

static int conlin_usr_cfg_parse(char *data)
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
        g_colink_usr_cfg.driver_mode = DEVICE_DRIVER_IIC_BP5758D;
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "PWM"))
    {
        g_colink_usr_cfg.driver_mode = DEVICE_DRIVER_PWM_05;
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
        g_colink_usr_cfg.output_chl[i] = ch_num->valuestring[0];
        LOG(LOG_LVL_INFO, "parse ch %d,%c\r\n", i, g_colink_usr_cfg.output_chl[i]);
    }

    if(DEVICE_DRIVER_PWM_05 == g_colink_usr_cfg.driver_mode)
    {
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
                goto __exit;
            }
            str_to_iocfg(pin->valuestring, &g_colink_usr_cfg.pwm_cfg[i].pio);

            if(freq->valueint < 1000 || freq->valueint > 16000)
                g_colink_usr_cfg.pwm_cfg[i].freq = 8000;
            else
                g_colink_usr_cfg.pwm_cfg[i].freq = freq->valueint;

            if(g_colink_usr_cfg.output_chl[i] == 'C')
                g_colink_usr_cfg.pwm_freq.cw = g_colink_usr_cfg.pwm_cfg[i].freq;
            if(g_colink_usr_cfg.output_chl[i] == 'R')
                g_colink_usr_cfg.pwm_freq.rgb = g_colink_usr_cfg.pwm_cfg[i].freq;

            LOG(LOG_LVL_INFO, "pwm_cfg idx = %d, freq %d\r\n", i, g_colink_usr_cfg.pwm_cfg[i].freq);
        }
    }

    if(DEVICE_DRIVER_IIC_BP5758D == g_colink_usr_cfg.driver_mode)
    {
        cJSON *sda = NULL;
        cJSON *scl = NULL;

        scl     = cJSON_GetObjectItem(iic_cfg, "scl");
        sda     = cJSON_GetObjectItem(iic_cfg, "sda");

        str_to_iocfg(scl->valuestring, &g_colink_usr_cfg.iic_cfg.scl);
        str_to_iocfg(sda->valuestring, &g_colink_usr_cfg.iic_cfg.sda);

        //LOG(LOG_LVL_INFO, "iic_cfg scl pin%d,sda pin%d\r\n", g_iic_hw_cfg.pin_scl, g_iic_hw_cfg.pin_sda);
    }

    for(int k=0;k<int_type_max;k++)
    {
        int_cfg =  cJSON_GetObjectItem(json_root, g_hw_int_cfg_arr[k]);

        if(!int_cfg)
            goto __exit;
        g_colink_usr_cfg.int_cfg[k] = int_cfg->valueint;
        LOG(LOG_LVL_INFO, "%s = %d\r\n", g_hw_int_cfg_arr[k], g_colink_usr_cfg.int_cfg[k]);
    }

    ret = 0;
__exit:
    cJSON_Delete(json_root);

    return ret;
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
    hal_flash_read_by_cache(COLINK_USR_CFG_FLASH_ADDRESS, COLINK_USR_CFG_LEN, (uint8_t *)cfg);
#else
    hal_flash_read(COLINK_USR_CFG_FLASH_ADDRESS, COLINK_USR_CFG_LEN, cfg);
#endif

    //cfg[COLINK_USR_CFG_LEN-1] = '\0';
    //LOG(LOG_LVL_INFO, "light_hw_cfg:\r\n%s\r\n" , cfg);
    end = strstr(cfg, "usr_cfg_end");
    if(end)
        end[0] = '\0';
    //LOG(LOG_LVL_INFO, "usr_hw_cfg:\r\n%s\r\n" , cfg);

    if(strlen(cfg))
    {
        if(0 == conlin_usr_cfg_parse(cfg))
        {
            LOG(LOG_LVL_INFO, "read usrcfg success\r\n");
        }
        else
        {
            memset(&g_colink_usr_cfg, 0, sizeof(g_colink_usr_cfg));

            memcpy(g_colink_usr_cfg.output_chl, g_default_output_chl, sizeof(g_default_output_chl));
            memcpy(g_colink_usr_cfg.pwm_cfg, g_default_pwm_cfg, sizeof(g_default_pwm_cfg));
            memcpy(&g_colink_usr_cfg.iic_cfg, &g_default_iic_cfg, sizeof(g_default_iic_cfg));
            memcpy(g_colink_usr_cfg.int_cfg, g_default_int_cfg, sizeof(g_default_int_cfg));

            g_colink_usr_cfg.pwm_freq.cw  = 8000;
            g_colink_usr_cfg.pwm_freq.rgb = 8000;

            g_colink_usr_cfg.driver_mode = DEVICE_DRIVER_IIC_BP5758D;

            LOG(LOG_LVL_INFO, "read usrcfg fail\r\n");
        }
    }

    OS_Free(cfg);

    return 0;
}


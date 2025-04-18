#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv.h"
#include "hal/hal_flash.h"
#include "flash_partition_table.h"

#include "colink_json_parse.h"
#include "colink_user_config.h"

#define COLINK_LIGHT_CFG_FLASH_ADDRESS          (USER_SPACE_OFFSET)
#define COLINK_LIGHT_CFG_SIZE                   (4 * 1024)

#define COLINK_LIGHT_CFG_LEN                    (512)


typedef struct colink_usr_config_t {
    uint8_t hw_drv_mode;
    uint8_t ch_mode[5];
    uint8_t pwm_pin[5];
    uint8_t pair_switch_num;
} colink_usr_config;

static colink_usr_config g_colink_usr_cfg;


int conlin_usr_cfg_parse(char *data)
{
    int ret = -1;
    cJSON *json_root = NULL;
    cJSON *dev_type = NULL;
    cJSON *ch_cfg = NULL;
    cJSON *ch_num = NULL;
    cJSON *pwm_pin = NULL;
    cJSON *pwm_pin_num = NULL;
    cJSON *pair_switch_num = NULL;

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        goto __exit;
    }

    dev_type        = cJSON_GetObjectItem(json_root, "dev_type");
    pair_switch_num = cJSON_GetObjectItem(json_root, "pair_switch_num");
    ch_cfg          = cJSON_GetObjectItem(json_root, "ch_cfg");
    pwm_pin         = cJSON_GetObjectItem(json_root, "pwm_pin");

    if (!dev_type || !ch_cfg)
    {
        goto __exit;
    }

    if(0 == colinkStrcmp(dev_type->valuestring, "IIC"))
    {
        g_colink_usr_cfg.hw_drv_mode = DEVICE_DRIVER_IIC_BP5758D;
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "PWM"))
    {
        g_colink_usr_cfg.hw_drv_mode = DEVICE_DRIVER_PWM_05;
    }
    else
    {
        LOG(LOG_LVL_INFO, "parse mode failed\r\n");
        goto __exit;
    }

    g_colink_usr_cfg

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
        g_colink_usr_cfg.ch_mode[i] = ch_num->valuestring[0];

        memset(item, 0, 10);
        sprintf(item, "ch%d_pin", i);
        pwm_pin_num = cJSON_GetObjectItem(pwm_pin, item);
        if (!pwm_pin_num)
        {
            LOG(LOG_LVL_INFO, "parse pwm pin%d failed\r\n", i);
            goto __exit;
        }
        g_colink_usr_cfg.pwm_pin[i] = (ch_num->valuestring[0]-'A')*15 + stoi(&ch_num->valuestring[1]);

    }

    ret = 0;
__exit:
    cJSON_Delete(json_root);

    return ret;
}



int colink_usr_cfg_init(void)
{
    char *cfg = OS_Malloc(COLINK_LIGHT_CFG_LEN);

    if (cfg == NULL)
    {
        return -1;
    }

    memset(&g_colink_usr_cfg, 0, sizeof(g_colink_usr_cfg));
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
        if(0 == conlin_usr_cfg_parse(cfg))
        {
            LOG(LOG_LVL_INFO, "read usrcfg success\r\n");
        }
        else
        {
            LOG(LOG_LVL_INFO, "read usrcfg fali\r\n");
        }
    }

    OS_Free(cfg);

    return 0;
}


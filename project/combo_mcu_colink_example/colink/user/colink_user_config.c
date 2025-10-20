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

#define COLINK_USR_CFG_SIZE                   (4 * 1024)
#define COLINK_USR_CFG_LEN                    (1024)


static colink_usr_config g_colink_usr_cfg;


static int str_to_iocfg(char *val_str, pio_cfg_t *cfg)
{
    if(!strlen(val_str))
        return -1;

    if(val_str[0] == 'A' || val_str[0] == 'a')
        cfg->port = COLINK_PORT_GPIOA;
    else if(val_str[0] == 'B' || val_str[0] == 'b')
        cfg->port = COLINK_PORT_GPIOB;
    else
        return -1;
    cfg->pin = atoi(&val_str[1]);
    if(cfg->pin >=16)
        return -1;

    cfg->en  = 1;

    LOG(LOG_LVL_INFO, "%d,%d,%d\r\n" ,cfg->en, cfg->port, cfg->pin);

    return 0;
}

int conlin_usr_cfg_parse(char *data)
{
    int ret = -1;
    cJSON *json_root = NULL;
    cJSON *dev_type = NULL;
    cJSON *key = NULL;
    cJSON *led = NULL;
    cJSON *cf1 = NULL;
    cJSON *sel = NULL;
    cJSON *cf = NULL;
    cJSON *relay = NULL;
    cJSON *s_switch = NULL;
    int relay_count = 0;
    int switch_count = 0;
    cJSON *item = NULL;

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        goto __exit;
    }

    dev_type    = cJSON_GetObjectItem(json_root, "dev_type");
    key         = cJSON_GetObjectItem(json_root, "key");
    led         = cJSON_GetObjectItem(json_root, "led");
    relay       = cJSON_GetObjectItem(json_root, "relay");

    if (!dev_type)
    {
        goto __exit;
    }

    //LOG(LOG_LVL_INFO, "%p,%p,%p,%p\r\n",dev_type,key,led,relay);
    //LOG(LOG_LVL_INFO, "%s,%s,%s\r\n",dev_type->valuestring,key->valuestring,led->valuestring);

    if(key) {
        LOG(LOG_LVL_INFO, "key val %s\r\n" , key->valuestring);
        if(str_to_iocfg(key->valuestring, &g_colink_usr_cfg.com[COLINK_PIN_TYPE_KEY]))
            goto __exit;
    }

    if(led) {
        LOG(LOG_LVL_INFO, "led val %s\r\n" , led->valuestring);
        if(str_to_iocfg(led->valuestring, &g_colink_usr_cfg.com[COLINK_PIN_TYPE_LED]))
            goto __exit;
    }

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
    }

    if(0 == colinkStrcmp(dev_type->valuestring, "MPS"))
    {
        g_colink_usr_cfg.type = COLINK_DEV_TYPE_MPS;
        sel = cJSON_GetObjectItem(json_root, "sel");
        cf1 = cJSON_GetObjectItem(json_root, "cf1");
        cf  = cJSON_GetObjectItem(json_root, "cf");
        if(sel && cf1 && cf) {
            LOG(LOG_LVL_INFO, "sel %s, cf1 %s,cf %s\r\n" , sel->valuestring,cf1->valuestring,cf->valuestring);
            if(str_to_iocfg(sel->valuestring, &g_colink_usr_cfg.com[COLINK_PIN_TYPE_SEL]))
                goto __exit;
            if(str_to_iocfg(cf1->valuestring, &g_colink_usr_cfg.com[COLINK_PIN_TYPE_CF1]))
                goto __exit;
            if(str_to_iocfg(cf->valuestring, &g_colink_usr_cfg.com[COLINK_PIN_TYPE_CF]))
                goto __exit;
        }
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "PS"))
    {
        g_colink_usr_cfg.type = COLINK_DEV_TYPE_PS;
        if(s_switch) {
            switch_count = cJSON_GetArraySize(s_switch);
            g_colink_usr_cfg.switch_num = switch_count;
            LOG(LOG_LVL_INFO, "switch num %d\r\n" , switch_count);
            for(int i=0;i<switch_count;i++) {
                item = cJSON_GetArrayItem(s_switch, i);
                if (cJSON_IsString(item)) {
                    if(str_to_iocfg(item->valuestring, &g_colink_usr_cfg.s_switch[i]))
                        goto __exit;
                }
            }
        }
    }
    else
    {
        LOG(LOG_LVL_INFO, "parse mode failed\r\n");
        goto __exit;
    }

    g_colink_usr_cfg.has = 1;

    ret = 0;
__exit:
    cJSON_Delete(json_root);

    return ret;
}


colink_usr_config *get_colink_usr_cfg(void)
{
    return &g_colink_usr_cfg;
}

int colink_usr_cfg_init(void)
{
    char *cfg = OS_Malloc(COLINK_USR_CFG_LEN);
    char *end = NULL;

    if (cfg == NULL)
    {
        return -1;
    }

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
    end[0] = '\0';
    LOG(LOG_LVL_INFO, "usr_hw_cfg:\r\n%s\r\n" , cfg);

    if(strlen(cfg))
    {
        if(0 == conlin_usr_cfg_parse(cfg))
        {
            LOG(LOG_LVL_INFO, "read usrcfg success\r\n");
        }
        else
        {
            memset(&g_colink_usr_cfg, 0, sizeof(g_colink_usr_cfg));
            LOG(LOG_LVL_INFO, "read usrcfg fali\r\n");
        }
    }

    OS_Free(cfg);

    return 0;
}


#include "colink_json_parse.h"
#include "colink_sysadapter.h"
#include "json/cJSON.h"
#include "utils/debug/log.h"

#include "usr_ctrl.h"

#include "coolkit_light.h"
#include "colink_light_timer.h"
#include "colink_lan.h"
#include "colink_power_strip.h"
#include "app_rhythm.h"
#include "ln_kv_api.h"

typedef struct
{
    char *item;
    int (*func_entry)(cJSON *obj, char **rsp);
} colink_item_entry_t;


static int colink_plug_set_switches(cJSON *obj, char **rsp);
static int colink_plug_set_configure(cJSON *obj, char **rsp);
static int colink_plug_set_timers(cJSON *obj, char **rsp);
static int colink_plug_set_alarmType(cJSON *obj, char **rsp);
static int colink_plug_set_sledOnline(cJSON *obj, char **rsp);
static int colink_plug_set_uiActive(cJSON *obj, char **rsp);
static int colink_plug_set_pulses(cJSON *obj, char **rsp);


#define COLINK_LIGHT_SET_ENTRY(name)     {#name, colink_plug_set_ ## name}

colink_item_entry_t colink_plug_cmd_map[] = {
    COLINK_LIGHT_SET_ENTRY(switches),
    COLINK_LIGHT_SET_ENTRY(configure),
    COLINK_LIGHT_SET_ENTRY(timers),
    COLINK_LIGHT_SET_ENTRY(alarmType),
    COLINK_LIGHT_SET_ENTRY(sledOnline),
    COLINK_LIGHT_SET_ENTRY(uiActive),
    COLINK_LIGHT_SET_ENTRY(pulses),
    //COLINK_LIGHT_SET_ENTRY(party),
    //COLINK_LIGHT_SET_ENTRY(leisure),
    //COLINK_LIGHT_SET_ENTRY(soft),
    //COLINK_LIGHT_SET_ENTRY(colorful),
};

#define COLINK_PLUG_CMD_MAP_SIZE  (sizeof(colink_plug_cmd_map)/sizeof(colink_item_entry_t))


static colink_plug_parse_swtiches(cJSON *switches, uint8_t *on_off)
{
        uint8_t plug_num = 0;
        cJSON *dev_item = NULL;
        cJSON *p_switch = NULL;
        cJSON *outlet = NULL;

        plug_num = cJSON_GetArraySize(switches);
        Log_e("plug_num %d", plug_num);
        for (int i = 0; i < plug_num; i++)
        {
            uint8_t outlet_idx = 0;
            dev_item = cJSON_GetArrayItem(switches, i);

            p_switch = cJSON_GetObjectItem(dev_item, "switch");

            outlet = cJSON_GetObjectItem(dev_item, "outlet");
            Log_e("outlet %d, switch %s", outlet->valueint, p_switch->valuestring);

            outlet_idx = outlet->valueint;
            if(outlet_idx < MAX_PLUG_NUM)
            {
                if(!colinkStrcmp(p_switch->valuestring, "off"))
                    on_off[outlet_idx] = 0;
                else if(!colinkStrcmp(p_switch->valuestring, "on"))
                    on_off[outlet_idx] = 1;
            }
            Log_e("outlet %d,  %d", outlet_idx , on_off[outlet_idx]);
        }

}

static int colink_plug_set_switches(cJSON *obj, char **rsp)
{
    cJSON *item_obj = NULL;
    cJSON *switches    = NULL;
    cJSON *ltype    = NULL;
    usrPlugState *sta = colink_plug_get_info()->state;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    switches = cJSON_GetObjectItem(obj, "switches");

    if(switches)
    {
        uint8_t on_off_val[MAX_PLUG_NUM] = {0};
        colink_plug_parse_swtiches(switches, on_off_val);
        for(int i=0; i<MAX_PLUG_NUM; i++) {
            sta[i].on_off = on_off_val[i];
            Log_e("outlet %d,  %d", i , sta[i].on_off);
        }
        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)sta, sizeof(usrPlugState));
    }

    return 0;
}

static int colink_plug_set_configure(cJSON *obj, char **rsp)
{
    cJSON *configure = NULL;
    usrPlugState *sta = colink_plug_get_info()->state;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    configure = cJSON_GetObjectItem(obj, "configure");

    if(configure)
    {
        uint8_t plug_num = 0;
        cJSON *dev_item = NULL;
        cJSON *p_strarup = NULL;
        cJSON *outlet = NULL;

        plug_num = cJSON_GetArraySize(configure);
        for (int i = 0; i < plug_num; i++)
        {
            uint8_t outlet_idx = 0;
            dev_item = cJSON_GetArrayItem(configure, i);

            p_strarup = cJSON_GetObjectItem(dev_item, "startup");
            outlet = cJSON_GetObjectItem(dev_item, "outlet");
            Log_e("outlet %d, switch %s", outlet->valueint, p_strarup->valuestring);

            outlet_idx = outlet->valueint;
            if(outlet_idx < MAX_PLUG_NUM)
            {
                if(!colinkStrcmp(p_strarup->valuestring, "off"))
                    sta[outlet_idx].startup = COLINK_PLUG_STARTUP_OFF;
                else if(!colinkStrcmp(p_strarup->valuestring, "on"))
                    sta[outlet_idx].startup = COLINK_PLUG_STARTUP_ON;
                else if(!colinkStrcmp(p_strarup->valuestring, "stay"))
                    sta[outlet_idx].startup = COLINK_PLUG_STARTUP_STAY;
            }
        }
        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)sta, sizeof(usrPlugState)*MAX_PLUG_NUM);
    }

    return 0;
}

static int colink_plug_set_timers(cJSON *obj, char **rsp)
{
    cJSON *json_root = obj;
    cJSON *timers_p = NULL;
    cJSON *mId = NULL;
    cJSON *one_timer_p = NULL;
    cJSON *timer_do_p = NULL;
    cJSON *timer_delay_p = NULL;
    cJSON *timer_switches = NULL;
    cJSON *timer_startDo_p = NULL;
    cJSON *timer_endDo_p = NULL;
    cJSON *json_temp_p = NULL;
    uint8_t timer_num = 0;
    uint8_t i = 0;
    colink_light_timer cfg_timer;

    if (!json_root)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    timers_p = cJSON_GetObjectItem(json_root, "timers");

    if (!timers_p)
    {
        colinkPrintf("no timer item\r\n");
        return -1;
    }

    timer_num = cJSON_GetArraySize(timers_p);

    colink_light_tmr_clear();

    for (i = 0; i < timer_num; i++)
    {
        memset(&cfg_timer, 0, sizeof(cfg_timer));
        one_timer_p = cJSON_GetArrayItem(timers_p, i);

        mId = cJSON_GetObjectItem(one_timer_p, "mId");
        strcpy(cfg_timer.mid, mId->valuestring);
        colinkPrintf("timer mid: %s\r\n", mId->valuestring);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "enabled");
        cfg_timer.enable = json_temp_p->valueint;
        colinkPrintf("timer enable: %d\r\n", cfg_timer.enable);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "at");
        colink_light_parse_time(json_temp_p->valuestring, &cfg_timer);
        colinkPrintf("timer at: %d\r\n", cfg_timer.time);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "type");
        if (!colinkStrcmp(json_temp_p->valuestring, "once"))
        {
            colinkPrintf("timer type: once\r\n");
            cfg_timer.type = 0;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");

            timer_delay_p = cJSON_GetObjectItem(timer_do_p, "period");
            timer_switches = cJSON_GetObjectItem(timer_do_p, "switches");
            if(timer_delay_p)
                cfg_timer.delay = timer_delay_p->valueint;
            colink_plug_parse_swtiches(timer_switches, cfg_timer.on_off);
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "repeat"))
        {
            colinkPrintf("timer type: repeat\r\n");
            cfg_timer.type = 1;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");

            timer_switches = cJSON_GetObjectItem(timer_do_p, "switches");
            colink_plug_parse_swtiches(timer_switches, cfg_timer.on_off);
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "duration"))
        {
            colinkPrintf("timer type: duration\r\n");
            cfg_timer.type = 2;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            timer_startDo_p = cJSON_GetObjectItem(one_timer_p, "startDo");
            if(timer_do_p || timer_startDo_p)
                json_temp_p = cJSON_GetObjectItem(timer_do_p , "switch");
            else if(timer_startDo_p)
                json_temp_p = cJSON_GetObjectItem(timer_startDo_p, "switch");

            if(json_temp_p)
            {
                if(!colinkStrcmp(json_temp_p->valuestring, "off"))
                    cfg_timer.dur[0].dur = 0;
                else if(!colinkStrcmp(json_temp_p->valuestring, "on"))
                    cfg_timer.dur[0].dur = 1;
            }

            colinkPrintf("timer start do: switch %s\r\n", json_temp_p->valuestring);
            timer_endDo_p = cJSON_GetObjectItem(one_timer_p, "endDo");
            if(timer_endDo_p)
            {
                json_temp_p = cJSON_GetObjectItem(timer_startDo_p, "switch");
                if(json_temp_p)
                {
                    if(!colinkStrcmp(json_temp_p->valuestring, "off"))
                        cfg_timer.dur[1].dur = 0;
                    else if(!colinkStrcmp(json_temp_p->valuestring, "on"))
                        cfg_timer.dur[1].dur = 1;
                }
            }
        }

        colink_light_tmr_insert(&cfg_timer);
    }

    //colink_light_tmr_save();

    return 0;
}

static int colink_plug_set_alarmType(cJSON *obj, char **rsp)
{
    cJSON *alarmType = NULL;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    alarmType = cJSON_GetObjectItem(obj, "alarmType");

    return 0;
}
static int colink_plug_set_sledOnline(cJSON *obj, char **rsp)
{
    cJSON *sledOnline = NULL;
    int uiActive_val = 0;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    sledOnline = cJSON_GetObjectItem(obj, "sledOnline");
    if(!sledOnline)
        return -1;

    if(!colinkStrcmp(sledOnline->valuestring, "off"))
        uiActive_val = 0;
    else if(!colinkStrcmp(sledOnline->valuestring, "on"))
        uiActive_val = 1;
    else
        return -1;

    return 0;
}
static int colink_plug_set_uiActive(cJSON *obj, char **rsp)
{
    cJSON *uiActive = NULL;
    int uiActive_val = 0;
    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    uiActive = cJSON_GetObjectItem(obj, "uiActive");
    if(!uiActive)
        return -1;

    uiActive_val = uiActive->valueint;

    return 0;
}
static int colink_plug_set_pulses(cJSON *obj, char **rsp)
{
    cJSON *pulses = NULL;
    usrPlugState *sta = colink_plug_get_info()->state;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return -1;
    }
    pulses = cJSON_GetObjectItem(obj, "pulses");

    if(pulses)
    {
        uint8_t plug_num = 0;
        cJSON *dev_item = NULL;
        cJSON *pluse = NULL;
        cJSON *outlet = NULL;
        cJSON *width = NULL;
        cJSON *p_switch = NULL;

        plug_num = cJSON_GetArraySize(pulses);
        for (int i = 0; i < plug_num; i++)
        {
            uint8_t outlet_idx = 0;
            dev_item = cJSON_GetArrayItem(pulses, i);

            pluse = cJSON_GetObjectItem(dev_item, "pluse");
            outlet = cJSON_GetObjectItem(dev_item, "outlet");
            width = cJSON_GetObjectItem(dev_item, "width");
            p_switch = cJSON_GetObjectItem(dev_item, "switch");
            Log_e("outlet %d, switch %s", outlet->valueint, pluse->valuestring);
            if(!pluse || !outlet || !width || !p_switch)
                continue;

            outlet_idx = outlet->valueint;
            if(outlet_idx < MAX_PLUG_NUM)
            {
                if(!colinkStrcmp(pluse->valuestring, "off"))
                    sta[outlet_idx].pluse_en = 0;
                else if(!colinkStrcmp(pluse->valuestring, "on"))
                    sta[outlet_idx].pluse_en = 1;

                if(!colinkStrcmp(p_switch->valuestring, "off"))
                    sta[outlet_idx].pluse_switch = 0;
                else if(!colinkStrcmp(p_switch->valuestring, "on"))
                    sta[outlet_idx].pluse_switch = 1;

                sta[outlet_idx].pluse_width = width->valueint;
            }
        }
        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)sta, sizeof(usrPlugState)*MAX_PLUG_NUM);
    }

    return 0;
}

int colink_fw_ver_json_packet(char **data)
{
    cJSON *root = NULL;

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    cJSON_AddStringToObject(root, "fwVersion", COLINK_FW_VERSION);
    *data = cJSON_PrintUnformatted(root);

    Log_e("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

int colink_startup_json_packet(char **data)
{
    cJSON *root = NULL;
#if 0
    int startup_sta = COLINK_LIGHT_STARTUP_ON;
    int r_len;

    if (ln_kv_has_key(DEVICE_COLINK_LIGHT_STARTUP))
    {
        ln_kv_get((const char *)DEVICE_COLINK_LIGHT_STARTUP, (void *)(&startup_sta), sizeof(startup_sta), &r_len);
    }
    if(startup_sta < 0 || startup_sta > COLINK_LIGHT_STARTUP_TOGGLE)
        return -1;

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    switch(startup_sta)
    {
        case COLINK_LIGHT_STARTUP_ON:
            cJSON_AddStringToObject(root, "startup", "on");
            break;
        case COLINK_LIGHT_STARTUP_OFF:
            cJSON_AddStringToObject(root, "startup", "off");
            break;
        case COLINK_LIGHT_STARTUP_STAY:
            cJSON_AddStringToObject(root, "startup", "stay");
            break;
        case COLINK_LIGHT_STARTUP_TOGGLE:
            cJSON_AddStringToObject(root, "startup", "toggle");
            break;
    }

    *data = cJSON_PrintUnformatted(root);

    Log_e("json packet [%s]", *data);
#endif
    cJSON_Delete(root);

    return 0;
}

int colink_net_json_parse(char *data)
{
    cJSON *json_root = NULL;
    cJSON *item_obj = NULL;
    char * rsp = NULL;
    bool find = false;

    os_printf("colink_net_json_parse [%s]", data);
    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    for(int i=0; i < COLINK_PLUG_CMD_MAP_SIZE; i++)
    {
        item_obj = cJSON_GetObjectItem(json_root, colink_plug_cmd_map[i].item);
        if (item_obj)
        {
            Log_e("item [%s] handle", colink_plug_cmd_map[i].item);
            colink_plug_cmd_map[i].func_entry(json_root, &rsp);
            find = true;
        }
    }

    cJSON_Delete(json_root);

    if(find && rsp)
    {
        colinkSendUpdate(rsp);
        OS_Free(rsp);
    }

    return 0;
}


int colink_plug_json_packet(char **data)
{

}

int colink_lan_json_packet(char **data)
{
    cJSON *root = NULL;
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();
    uint8_t  cipher[64];
    size_t olen = 0;

    root = cJSON_CreateObject();
    if(!root)
        return -1;

    mbedtls_base64_encode(cipher, 64, &olen, p_lan->iv, AES_CBC_IV_LENGTH);

    cJSON_AddNumberToObject(root, "seq", p_lan->seq++);
    cJSON_AddStringToObject(root, "sequence", p_lan->remote_seq);
    cJSON_AddNumberToObject(root, "error", 0);
    cJSON_AddBoolToObject(root, "encrypt", p_lan->encrypt);
    cJSON_AddStringToObject(root, "iv", cipher);

    *data = cJSON_PrintUnformatted(root);
    Log_e("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

int colink_lan_json_parse(char *data)
{
    cJSON *json_root = NULL;
    cJSON *sequence = NULL;
    cJSON *deviceid = NULL;
    cJSON *encrypt = NULL;
    cJSON *iv = NULL;
    cJSON *selfApikey = NULL;
    cJSON *data_payload = NULL;
    char *data_payload_decrypt = NULL;
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        return -1;
    }

    //seq = cJSON_GetObjectItem(json_root, "seq");
    sequence = cJSON_GetObjectItem(json_root, "sequence");
    memset(p_lan->remote_seq, 0, sizeof(p_lan->remote_seq));
    strcpy(p_lan->remote_seq, sequence->valuestring);
    LOG(LOG_LVL_INFO, "sequence: %s\r\n", sequence->valuestring);

    deviceid = cJSON_GetObjectItem(json_root, "deviceid");
    LOG(LOG_LVL_INFO, "deviceid: %s\r\n", deviceid->valuestring);

    encrypt = cJSON_GetObjectItem(json_root, "encrypt");
    LOG(LOG_LVL_INFO, "encrypt: %d\r\n", cJSON_IsTrue(encrypt));

    iv = cJSON_GetObjectItem(json_root, "iv");
    LOG(LOG_LVL_INFO, "iv: %s\r\n", iv->valuestring);

    selfApikey = cJSON_GetObjectItem(json_root, "selfApikey");
    LOG(LOG_LVL_INFO, "selfApikey: %s\r\n", selfApikey->valuestring);

    data_payload = cJSON_GetObjectItem(json_root, "data");
    LN_COLINK_MALLOC(data_payload_decrypt, AES_CBC_DST_BUF_LENGTH, 0);
    if(p_lan->encrypt)
    {
        size_t olen = 0;
#if 0
        uint8_t iv_val[16];

        mbedtls_base64_decode(iv_val, 16, &olen, iv->valuestring, strlen(iv->valuestring));
        //p_lan->pXcrypt->md5(p_lan->pXcrypt->colinkApikey, key_val);
        hexdump(LOG_LVL_INFO, "[iv]", (void *)iv_val, olen);
        //hexdump(LOG_LVL_INFO, "[key]", (void *)key_val, 24);

        //p_lan->pXcrypt->encrypt(data_payload->valuestring, iv_val, p_lan->pKeyMd5, fasgfgsg);
        p_lan->pXcrypt->decrypt(data_payload->valuestring, iv_val, p_lan->pKeyMd5, data_payload_decrypt);
#else
        coolkitLightLanDecrypt(iv->valuestring, data_payload->valuestring, p_lan->pXcrypt->colinkApikey, data_payload_decrypt);
        olen = strlen(data_payload_decrypt);
        for(int i=0;i<olen;i++)
        {
            if(data_payload_decrypt[olen-i] == '}')
            {
                data_payload_decrypt[olen-i+1] = '\0';
                break;
            }
        }
#endif
        //hexdump(LOG_LVL_INFO, "[lan]", (void *)data_payload_decrypt, 64);
    }
    else
    {
        strcpy(data_payload_decrypt, data_payload->valuestring);
    }
    LOG(LOG_LVL_INFO, "data_payload_decrypt: %s\r\n", data_payload_decrypt);

    LOG(LOG_LVL_INFO, "uri: %s\r\n", p_lan->uri);
    if(strstr(p_lan->uri, "switch") || strstr(p_lan->uri, "dimmable")) {
        colink_net_json_parse(data_payload_decrypt);
    } else if(strstr(p_lan->uri, "encrypt")) {
        //cJSON *data_encrypt = cJSON_GetObjectItem(data_payload, "encrypt");
        //p_lan->encrypt = cJSON_IsTrue(data_encrypt);
        if(strstr(data_payload_decrypt, "false"))
            p_lan->encrypt = 0;
        else if(strstr(data_payload_decrypt, "true"))
            p_lan->encrypt = 1;
    } else if(strstr(p_lan->uri, "password")) {

    } else if(strstr(p_lan->uri, "identify")) {
        //colink_light_msg_send(COLINK_LIGHT_MSG_RHYTHM_IDENTIFY, NULL, 0);
    } else if(strstr(p_lan->uri, "startup")) {
        int startup_sta = COLINK_PLUG_STARTUP_ON;
        if(strstr(data_payload_decrypt, "off"))
            startup_sta = COLINK_PLUG_STARTUP_OFF;
        else if(strstr(data_payload_decrypt, "on"))
            startup_sta = COLINK_PLUG_STARTUP_ON;
        else if(strstr(data_payload_decrypt, "stay"))
            startup_sta = COLINK_PLUG_STARTUP_STAY;

        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)(&startup_sta), sizeof(startup_sta));
    }

    if(data_payload_decrypt)
    {
        OS_Free(data_payload_decrypt);
    }

    cJSON_Delete(json_root);

    return 0;
}


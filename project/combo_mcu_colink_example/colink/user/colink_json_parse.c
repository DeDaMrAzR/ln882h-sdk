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


static int colink_app_set_timers(cJSON *obj);
static int colink_plug_control_parse(cJSON *obj, usrPlugState *state);

static int colink_app_set_timers(cJSON *obj)
{
    cJSON *json_root = obj;
    cJSON *timers_p = NULL;
    cJSON *mId = NULL;
    cJSON *one_timer_p = NULL;
    cJSON *timer_do_p = NULL;
    cJSON *timer_startDo_p = NULL;
    cJSON *timer_endDo_p = NULL;
    cJSON *json_temp_p = NULL;
    uint8_t timer_num = 0;
    uint8_t i = 0;
    LightState state;
    colink_light_timer cfg_timer;
    bool find = false;

    if (!json_root)
    {
        colinkPrintf("parse json failed\r\n");
        return find;
    }
    timers_p = cJSON_GetObjectItem(json_root, "timers");

    if (!timers_p)
    {
        colinkPrintf("no timer item\r\n");
        return find;
    }

    timer_num = cJSON_GetArraySize(timers_p);
    if(timer_num) {
        find = true;
    }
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

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "type");
        if (!colinkStrcmp(json_temp_p->valuestring, "once"))
        {
            colinkPrintf("timer type: once\r\n");
            cfg_timer.type = 0;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            colink_plug_control_parse(timer_do_p, &cfg_timer.plug);
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "repeat"))
        {
            colinkPrintf("timer type: repeat\r\n");
            cfg_timer.type = 1;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            colink_plug_control_parse(timer_do_p, &cfg_timer.plug);
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "duration"))
        {
            colinkPrintf("timer type: duration\r\n");
            cfg_timer.type = 2;
            timer_startDo_p = cJSON_GetObjectItem(one_timer_p, "startDo");
            json_temp_p = cJSON_GetObjectItem(timer_startDo_p, "switch");

            colinkPrintf("timer start do: switch %s\r\n", json_temp_p->valuestring);
            timer_endDo_p = cJSON_GetObjectItem(one_timer_p, "endDo");
            json_temp_p = cJSON_GetObjectItem(timer_endDo_p, "switch");
            colinkPrintf("timer end do: switch %s\r\n", json_temp_p->valuestring);
        }
        json_temp_p = cJSON_GetObjectItem(one_timer_p, "at");
        colink_light_parse_time(json_temp_p->valuestring, &cfg_timer);
        colink_light_tmr_insert(&cfg_timer);
        colinkPrintf("timer at: %d\r\n", cfg_timer.time);
    }

    return find;
}

static int colink_plug_set_config(cJSON *obj)
{
    cJSON *configure = NULL;
    plug_startup_cfg *startup_cfg;

    bool find = false;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return find;
    }
    configure = cJSON_GetObjectItem(obj, "configure");

    if(configure)
    {
        uint8_t plug_num = 0;
        cJSON *dev_item = NULL;
        cJSON *p_strarup = NULL;
        cJSON *outlet = NULL;

        plug_num = cJSON_GetArraySize(configure);
        if(plug_num) {
            find = true;
        }

        for (int i = 0; i < plug_num; i++)
        {

            uint8_t outlet_idx = 0;
            dev_item = cJSON_GetArrayItem(configure, i);

            p_strarup = cJSON_GetObjectItem(dev_item, "startup");
            outlet = cJSON_GetObjectItem(dev_item, "outlet");

            outlet_idx = outlet->valueint;
            if(outlet_idx < startup_cfg->max_outlet)
            {
                if(!colinkStrcmp(p_strarup->valuestring, "off"))
                    startup_cfg->status[outlet_idx] = COLINK_PLUG_STARTUP_OFF;
                else if(!colinkStrcmp(p_strarup->valuestring, "on"))
                    startup_cfg->status[outlet_idx] = COLINK_PLUG_STARTUP_ON;
                else if(!colinkStrcmp(p_strarup->valuestring, "stay"))
                    startup_cfg->status[outlet_idx] = COLINK_PLUG_STARTUP_STAY;

            }

        }

        ln_kv_set((const char *)DEVICE_COLINK_LIGHT_STARTUP, (void *)(&startup_cfg), sizeof(startup_cfg));
    }

    return find;
}

static int colink_plug_control_parse(cJSON *obj, usrPlugState *state)
{
    cJSON *item_obj = NULL;
    cJSON *switches    = NULL;
    cJSON *ltype    = NULL;
    bool find = false;

    switches = cJSON_GetObjectItem(obj, "switches");
    if(switches)
    {
        uint8_t plug_num = 0;
        cJSON *dev_item = NULL;
        cJSON *p_switch = NULL;
        cJSON *outlet = NULL;

        plug_num = cJSON_GetArraySize(switches);
        if(plug_num) {
            find = true;
        }
        for (int i = 0; i < plug_num; i++)
        {
            uint8_t outlet_idx = 0;
            dev_item = cJSON_GetArrayItem(switches, i);

            p_switch = cJSON_GetObjectItem(dev_item, "switch");

            outlet = cJSON_GetObjectItem(dev_item, "outlet");
            outlet_idx = outlet->valueint;
            if(outlet_idx < state->max_outlet)
            {
                if(!colinkStrcmp(p_switch->valuestring, "off"))
                    state->on_off[outlet_idx] = 0;
                else if(!colinkStrcmp(p_switch->valuestring, "on"))
                    state->on_off[outlet_idx] = 1;
            }
            Log_e("outlet %d,  %d", outlet_idx , state->on_off[outlet_idx]);
        }
        find = true;
    }

    return find;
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
    //LightState *p_state = colink_light_get_state();
    cJSON *json_root = NULL;
    usrPlugState state;

    os_printf("colink_net_json_parse [%s]", data);
    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    if(colink_app_set_timers(json_root)) {
        colink_light_tmr_save();
    } else if(colink_plug_set_config(json_root)) {

    } else if(colink_plug_control_parse(json_root, &state)) {

    }

    cJSON_Delete(json_root);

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

        ln_kv_set((const char *)DEVICE_COLINK_LIGHT_STARTUP, (void *)(&startup_sta), sizeof(startup_sta));
    }

    if(data_payload_decrypt)
    {
        OS_Free(data_payload_decrypt);
    }

    cJSON_Delete(json_root);

    return 0;
}


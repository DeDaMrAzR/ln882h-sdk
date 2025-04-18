#include "colink_json_parse.h"
#include "colink_sysadapter.h"
#include "json/cJSON.h"
#include "utils/debug/log.h"

#include "usr_ctrl.h"

#include "coolkit_light.h"
#include "colink_light_timer.h"
#include "colink_lan.h"
#include "app_rhythm.h"
#include "i2c_gpio.h"
#include "ln_pwm.h"


typedef struct
{
    char *item;
    int (*set_func)(cJSON *obj, usrLightState *state);
} colink_item_entry_t;

static int colink_light_state_parse(cJSON *obj, usrLightState *state);
static int colink_app_set_timers(cJSON *obj);
static int colink_app_set_lightScenes(cJSON *obj);

extern     int g_match_change_thed_times;
#define COLINK_LIGHT_SET_ENTRY(obj)     {#obj, colink_light_state_parse}

colink_item_entry_t colink_light_item_map[] = {
    COLINK_LIGHT_SET_ENTRY(white),
    COLINK_LIGHT_SET_ENTRY(color),
    COLINK_LIGHT_SET_ENTRY(bright),
    COLINK_LIGHT_SET_ENTRY(goodNight),
    COLINK_LIGHT_SET_ENTRY(read),
    COLINK_LIGHT_SET_ENTRY(nightLight),
    COLINK_LIGHT_SET_ENTRY(computer),
    COLINK_LIGHT_SET_ENTRY(party),
    COLINK_LIGHT_SET_ENTRY(leisure),
    COLINK_LIGHT_SET_ENTRY(soft),
    COLINK_LIGHT_SET_ENTRY(colorful),
};

#define COLINK_LIGHT_ITEM_MAP_SIZE  (sizeof(colink_light_item_map)/sizeof(colink_item_entry_t))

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
            colink_light_control_parse(timer_do_p, &cfg_timer.light);
            //colink_light_state_ntoh(&state, &cfg_timer.light);

            /*json_temp_p = cJSON_GetObjectItem(timer_do_p, "switch");
            colinkPrintf("timer do: switch %s\r\n", json_temp_p->valuestring);
            if(0 == colinkStrcmp(json_temp_p->valuestring, "on"))
            {
                cfg_timer.enable = true;
            }
            else if(0 == colinkStrcmp(json_temp_p->valuestring, "off"))
            {
                cfg_timer.enable = false;
            }*/
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "repeat"))
        {
            colinkPrintf("timer type: repeat\r\n");
            cfg_timer.type = 1;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            colink_light_control_parse(timer_do_p, &cfg_timer.light);
            //colink_light_state_ntoh(&state, &cfg_timer.light);
            /*json_temp_p = cJSON_GetObjectItem(timer_do_p, "switch");
            colinkPrintf("timer do: switch %s\r\n", json_temp_p->valuestring);
            if(0 == colinkStrcmp(json_temp_p->valuestring, "on"))
            {
                cfg_timer.enable = true;
            }
            else if(0 == colinkStrcmp(json_temp_p->valuestring, "off"))
            {
                cfg_timer.enable = false;
            }*/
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

static int colink_app_set_lightScenes(cJSON *obj)
{
    return 0;
}

static int colink_app_set_config(cJSON *obj)
{
    cJSON *startup = NULL;
    int startup_sta = COLINK_LIGHT_STARTUP_ON;

    bool find = false;

    if (!obj)
    {
        colinkPrintf("parse json failed\r\n");
        return find;
    }
    startup = cJSON_GetObjectItem(obj, "startup");

    if(startup)
    {
         colinkPrintf("startup %s\r\n", startup->valuestring);
            find = true;
        if(!colinkStrcmp(startup->valuestring, "off"))
            startup_sta = COLINK_LIGHT_STARTUP_OFF;
        else if(!colinkStrcmp(startup->valuestring, "on"))
            startup_sta = COLINK_LIGHT_STARTUP_ON;
        else if(!colinkStrcmp(startup->valuestring, "stay"))
            startup_sta = COLINK_LIGHT_STARTUP_STAY;
        else if(!colinkStrcmp(startup->valuestring, "toggle"))
            startup_sta = COLINK_LIGHT_STARTUP_TOGGLE;

        ln_kv_set((const char *)DEVICE_COLINK_LIGHT_STARTUP, (void *)(&startup_sta), sizeof(startup_sta));
    }
    return find;
}

static int colink_light_state_parse(cJSON *obj, usrLightState *state)
{
    cJSON *br = cJSON_GetObjectItem(obj, "br");
    cJSON *cw = cJSON_GetObjectItem(obj, "ct");
    cJSON *r = cJSON_GetObjectItem(obj, "r");
    cJSON *g = cJSON_GetObjectItem(obj, "g");
    cJSON *b = cJSON_GetObjectItem(obj, "b");
    cJSON *tf = cJSON_GetObjectItem(obj, "tf");
    cJSON *sp = cJSON_GetObjectItem(obj, "sp");

    if(br) {
        state->br = br->valueint;
        Log_e("br %d", state->br);
    }
    if(cw) {
        state->cw = cw->valueint;
        Log_e("cw %d", state->cw);
    }
    if(r) {
        state->r = r->valueint;
        Log_e("r %d", state->r);
    }
    if(g) {
        state->g = g->valueint;
        Log_e("g %d", state->g);
    }
    if(b) {
        state->b = b->valueint;
        Log_e("b %d", state->b);
    }
    if(tf) {
        state->tf = tf->valueint;
        Log_e("tf %d", state->tf);
    }
    if(sp) {
        state->sp = sp->valueint;
        Log_e("sp %d", state->sp);
    }

    return 0;
}

static int colink_light_control_parse(cJSON *obj, usrLightState *state)
{
    cJSON *item_obj = NULL;
    cJSON *onoff    = NULL;
    cJSON *ltype    = NULL;
    bool find = false;

    onoff = cJSON_GetObjectItem(obj, "switch");
    if(onoff)
    {
        if(0 == colinkStrcmp(onoff->valuestring, "on"))
        {
            state->on_off = 1;
        }
        else if(0 == colinkStrcmp(onoff->valuestring, "off"))
        {
            state->on_off = 0;
        }
        Log_e("on_off %d", state->on_off);
        find = true;
    }

    ltype = cJSON_GetObjectItem(obj, "ltype");
    if(ltype)
    {
        for(int i=0;i<COLINK_LIGHT_ITEM_MAP_SIZE;i++)
        {
            if(0 == colinkStrcmp(ltype->valuestring, colink_light_item_map[i].item))
            {
                state->mode = i+1;
                Log_e("ltype %d", state->mode);
                break;
            }
        }
        find = true;
    }

    for(int i=0; i < COLINK_LIGHT_ITEM_MAP_SIZE; i++)
    {
        item_obj = cJSON_GetObjectItem(obj, colink_light_item_map[i].item);
        if (item_obj)
        {
            Log_e("item [%s] handle", colink_light_item_map[i].item);
            colink_light_item_map[i].set_func(item_obj, state);
            find = true;
        }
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

    cJSON_Delete(root);

    return 0;
}


int colink_light_json_packet(char **data)
{
    cJSON *root = NULL;
    cJSON *light_mode = NULL;
    LightState *p_state = colink_light_get_state();

    root = cJSON_CreateObject();
    if(!root)
        return -1;

    cJSON_AddStringToObject(root, "switch", p_state->on_off?"on":"off" );
    if(p_state->on_off)
    {
        cJSON_AddStringToObject(root, "ltype", colink_light_item_map[p_state->mode-1].item);
        cJSON_AddItemToObject(root, colink_light_item_map[p_state->mode-1].item, light_mode = cJSON_CreateObject());
        if(LIGHT_MODE_WHITE == p_state->mode) {
            cJSON_AddNumberToObject(light_mode, "br", p_state->white.br);
            cJSON_AddNumberToObject(light_mode, "ct", p_state->white.cw);

        } else if (LIGHT_MODE_COLOR == p_state->mode) {
            cJSON_AddNumberToObject(light_mode, "br", p_state->color.br);
            cJSON_AddNumberToObject(light_mode, "r", p_state->color.r);
            cJSON_AddNumberToObject(light_mode, "g", p_state->color.g);
            cJSON_AddNumberToObject(light_mode, "b", p_state->color.b);

        } else if (LIGHT_MODE_BRIGHT <= p_state->mode &&  LIGHT_MODE_WORK >= p_state->mode) {
            StaticSceneMode *mode;
            if(LIGHT_MODE_BRIGHT == p_state->mode)
                mode = &p_state->bright;
            else if(LIGHT_MODE_GOOD_NIGHT == p_state->mode)
                mode = &p_state->good_night;
            else if(LIGHT_MODE_READ == p_state->mode)
                mode = &p_state->read;
            else if(LIGHT_MODE_NIGHT_LIGHT == p_state->mode)
                mode = &p_state->night_light;
            else if(LIGHT_MODE_WORK == p_state->mode)
                mode = &p_state->work;

            cJSON_AddNumberToObject(light_mode, "br", mode->br);
            //cJSON_AddNumberToObject(light_mode, "ct", mode->cw);
            cJSON_AddNumberToObject(light_mode, "r", mode->r);
            cJSON_AddNumberToObject(light_mode, "g", mode->g);
            cJSON_AddNumberToObject(light_mode, "b", mode->b);

        } else if (LIGHT_MODE_PARTY <= p_state->mode &&  LIGHT_MODE_COLORFUL >= p_state->mode) {
            DynamicSceneMode *mode;
            if(LIGHT_MODE_PARTY == p_state->mode)
                mode = &p_state->party;
            else if(LIGHT_MODE_LEISURE == p_state->mode)
                mode = &p_state->leisure;
            else if(LIGHT_MODE_SOFT == p_state->mode)
                mode = &p_state->soft;
            else if(LIGHT_MODE_COLORFUL == p_state->mode)
                mode = &p_state->colorful;

            cJSON_AddNumberToObject(light_mode, "br", mode->br);
            cJSON_AddNumberToObject(light_mode, "r", mode->r);
            cJSON_AddNumberToObject(light_mode, "g", mode->g);
            cJSON_AddNumberToObject(light_mode, "b", mode->b);
            cJSON_AddNumberToObject(light_mode, "tf", mode->tf);
            cJSON_AddNumberToObject(light_mode, "sp", mode->sp);
        }
    }

    *data = cJSON_PrintUnformatted(root);
    Log_e("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

int colink_net_json_parse(char *data)
{
    LightState *p_state = colink_light_get_state();
    usrLightState usr_state;
    cJSON *json_root = NULL;

    os_printf("colink_net_json_parse [%s]", data);
    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    memset(&usr_state, 0, sizeof(usr_state));
    colink_light_state_ntoh(p_state, &usr_state);

    if(colink_light_control_parse(json_root, &usr_state)) {
        colink_light_state_hton(&usr_state, p_state);
        colink_light_msg_send(COLINK_LIGHT_MSG_UPDATE, NULL, 0);
    } else if(colink_app_set_timers(json_root)) {
        colink_light_tmr_save();
    } else if(colink_app_set_lightScenes(json_root)) {

    } else if(colink_app_set_config(json_root)) {

    } else {

    }

    cJSON_Delete(json_root);

    return 0;
}

int colink_lan_json_packet(char **data)
{
    cJSON *root = NULL;
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();
    char cipher[64];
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
        colink_light_msg_send(COLINK_LIGHT_MSG_RHYTHM_IDENTIFY, NULL, 0);
    } else if(strstr(p_lan->uri, "startup")) {
        int startup_sta = COLINK_LIGHT_STARTUP_ON;
        if(strstr(data_payload_decrypt, "off"))
            startup_sta = COLINK_LIGHT_STARTUP_OFF;
        else if(strstr(data_payload_decrypt, "on"))
            startup_sta = COLINK_LIGHT_STARTUP_ON;
        else if(strstr(data_payload_decrypt, "stay"))
            startup_sta = COLINK_LIGHT_STARTUP_STAY;
        else if(strstr(data_payload_decrypt, "toggle"))
            startup_sta = COLINK_LIGHT_STARTUP_TOGGLE;
        ln_kv_set((const char *)DEVICE_COLINK_LIGHT_STARTUP, (void *)(&startup_sta), sizeof(startup_sta));
    } else if(strstr(p_lan->uri, "rhythmMode")) {
        cJSON *ip = NULL;
        cJSON *port = NULL;
        cJSON *token = NULL;
        cJSON *rid = NULL;
        cJSON *rhythm = NULL;
        cJSON *data_base = cJSON_Parse(data_payload_decrypt);
        LOG(LOG_LVL_INFO, "data_payload: %s\r\n", data_payload_decrypt);

        rhythm = cJSON_GetObjectItem(data_base, "rhythm");
        if(rhythm->valueint)
        {
            ip = cJSON_GetObjectItem(data_base, "ip");
            port = cJSON_GetObjectItem(data_base, "port");
            token = cJSON_GetObjectItem(data_base, "token");
            rid = cJSON_GetObjectItem(data_base, "rid");
            memset(p_lan->remote_ip, 0, sizeof(p_lan->remote_ip));
            strcpy(p_lan->remote_ip, ip->valuestring);
            p_lan->udp_port = port->valueint;
            if(!p_lan->udp_port)
                p_lan->udp_port = 8082;
            LOG(LOG_LVL_INFO, "rhythmMode: %s, %d\r\n", p_lan->remote_ip, p_lan->udp_port);
            //p_lan->udp_open();
            p_lan->rhythm_rid = rid->valueint;
            coolkitLightRhythmStart((uint32_t)token->valueint, rid->valueint);
            memset(p_lan->cd, 0, sizeof(p_lan->cd));
            colink_lan_msg_send(COLINK_LAN_MSG_UDP_OPEN, NULL, 0);
        }
        else
        {
            coolkitLightRhythmStop();
            p_lan->rhythm_rid = 0;
            colink_lan_msg_send(COLINK_LAN_MSG_UDP_CLOSE, NULL, 0);
            //p_lan->udp_close();
        }
        cJSON_Delete(data_base);
    }

    if(data_payload_decrypt)
    {
        OS_Free(data_payload_decrypt);
    }

    cJSON_Delete(json_root);

    return 0;
}

int colink_rhythm_json_parse(char *data)
{
    cJSON *json_root = NULL;
    cJSON *token = NULL;
    cJSON *rd = NULL;
    cJSON *rid = NULL;
    cJSON *cd = NULL;
    int rd_num = 0;
    int cd_num = 0;
    uint16_t cd_arr[4];
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();
    int ret = 0;

    LOG(LOG_LVL_INFO, "colink_rhythm_json_parse :%s\r\n", data);

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        return -1;
    }

    token = cJSON_GetObjectItem(json_root, "token");
    rd = cJSON_GetObjectItem(json_root, "rd");
    LOG(LOG_LVL_INFO, "token=%d\r\n" ,token->valueint);

    if (!rd)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        ret = -1;
        goto __exit;
    }

    rd_num = cJSON_GetArraySize(rd);
    for (int i = 0; i < rd_num; i++)
    {
        cJSON *one_rid_p = NULL;
        one_rid_p = cJSON_GetArrayItem(rd, i);
        rid = cJSON_GetObjectItem(one_rid_p, "rid");
        cd = cJSON_GetObjectItem(one_rid_p, "cd");
        cd_num = cJSON_GetArraySize(cd);
        LOG(LOG_LVL_INFO, "cd_num %d\r\n" , cd_num);
        LOG(LOG_LVL_INFO, "rid %d\r\n" , rid->valueint);

        if(rid->valueint != p_lan->rhythm_rid)
            continue;

        if(!one_rid_p || !rid ||!cd || 4 != cd_num)
        {
            ret = -1;
            goto __exit;
        }

        LOG(LOG_LVL_INFO, "cd: ");
        for (int j = 0; j < cd_num; j++)
        {
            cJSON *one_cd_p = NULL;
            one_cd_p = cJSON_GetArrayItem(cd, j);
            cd_arr[j] = one_cd_p->valueint;
        }
        if(cd_arr[0]==p_lan->cd[0] && cd_arr[1]==p_lan->cd[1] && 
                    cd_arr[2]==p_lan->cd[2] && cd_arr[3]==p_lan->cd[3])
            continue;
        else
            memcpy(p_lan->cd, cd_arr, sizeof(cd_arr));
        LOG(LOG_LVL_INFO, "%d,%d,%d,%d\r\n" , cd_arr[0],cd_arr[1],cd_arr[2],cd_arr[3]);
        coolkitLightRhythmUpdate((uint32_t)token->valueint, rid->valueint, cd_arr);
    }

__exit:
    cJSON_Delete(json_root);

    return ret;
}

int conlin_light_hw_cfg_parse(char *data, uint8_t *mode, uint8_t *ch)
{
    int ret = -1;
    cJSON *json_root = NULL;
    cJSON *dev_type = NULL;
    cJSON *ch_cfg = NULL;
    cJSON *ch_num = NULL;
    cJSON *iic_cfg = NULL;
    cJSON *pwm_cfg = NULL;
    cJSON *match_times = NULL;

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
    match_times =  cJSON_GetObjectItem(json_root, "pair_onoff_count");

    if (!dev_type || !ch_cfg)
    {
        goto __exit;
    }

    if(0 == colinkStrcmp(dev_type->valuestring, "IIC"))
    {
        *mode = DEVICE_DRIVER_IIC_BP5758D;
    }
    else if(0 == colinkStrcmp(dev_type->valuestring, "PWM"))
    {
        *mode = DEVICE_DRIVER_PWM_05;
    }
    else
    {
        LOG(LOG_LVL_INFO, "parse mode failed\r\n");
        goto __exit;
    }

    if(match_times)
    {
        if(match_times->valueint > 0)
            g_match_change_thed_times = match_times->valueint;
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
        ch[i] = ch_num->valuestring[0];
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
                goto __exit;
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
        LOG(LOG_LVL_INFO, "iic_cfg pin%d,%d\r\n", g_iic_hw_cfg.pin_scl, g_iic_hw_cfg.pin_sda);
    }
    ret = 0;
__exit:
    cJSON_Delete(json_root);

    return ret;
}


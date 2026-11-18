#include "json/cJSON.h"
#include "utils/debug/log.h"
#include "usr_ctrl.h"
#include "ln_kv_api.h"

#include "colink_json_parse.h"
#include "colink_sysadapter.h"
#include "colink_light_control.h"
#include "colink_light_timer.h"
#include "colink_lan.h"
#include "colink_network.h"
#include "colink_plug_control.h"
#include "colink_remote_control.h"
#include "colink_mcu_driver_port.h"
#include "colink_wifi_driver_port.h"
#include "colink_energy.h"
#include "colink_profile.h"
#include "colink_user_config.h"

#include <math.h>


typedef struct
{
    char *item;
    int (*func_entry)(cJSON *obj, char **rsp);
} colink_item_parse_entry_t;

enum {
    COLINK_SWITCH_PARSE_NORMAL = 0,
    COLINK_SWITCH_PARSE_TIMERS,
};
typedef struct
{
    char *item;
    int (*func_entry)(char **data);
} colink_item_pkt_entry_t;

const char *g_startup_str_val[3] = {
    "off",
    "on",
    "stay",
};
static uint8_t g_cmd_src_type = COLINK_APP_CMD_UNKNOWN;

static int colink_plug_set_switches(cJSON *obj, char **rsp);
static int colink_plug_set_configure(cJSON *obj, char **rsp);
static int colink_plug_set_timers(cJSON *obj, char **rsp);
static int colink_plug_set_alarmType(cJSON *obj, char **rsp);
static int colink_plug_set_sledOnline(cJSON *obj, char **rsp);
static int colink_plug_set_uiActive(cJSON *obj, char **rsp);
static int colink_plug_set_pulses(cJSON *obj, char **rsp);
static int colink_plug_set_oneKwh(cJSON *obj, char **rsp);
static int colink_plug_set_hundredDaysKwh(cJSON *obj, char **rsp);
static int colink_plug_set_h186DaysKwh(cJSON *obj, char **rsp);
static int colink_plug_set_timeZone(cJSON *obj, char **rsp);
static int colink_plug_set_ssid(cJSON *obj, char **rsp);
static int colink_plug_set_TZ(cJSON *obj, char **rsp);
static int colink_plug_set_learnMode(cJSON *obj, char **rsp);
static int colink_plug_set_remoteCtrlList(cJSON *obj, char **rsp);
static int colink_plug_set_swMode(cJSON *obj, char **rsp);
static int colink_plug_set_backlight(cJSON *obj, char **rsp);
static int colink_plug_set_locks(cJSON *obj, char **rsp);

static int colink_plug_pkt_switches(char **data);
static int colink_plug_pkt_configure(char **data);
static int colink_plug_pkt_alarmType(char **rsp);
static int colink_plug_pkt_sledOnline(char **data);
static int colink_plug_pkt_uiActive(char **rsp);
static int colink_plug_pkt_pulses(char **data);
static int colink_plug_pkt_oneKwh(char **data);
static int colink_plug_pkt_hundredDaysKwh(char **data);
static int colink_plug_pkt_h186DaysKwh(char **data);
static int colink_plug_pkt_remoteCtrlList(char **data);
static int colink_plug_pkt_swMode(char **data);
static int colink_plug_pkt_backlight(char **data);
static int colink_plug_pkt_locks(char **data);
static int colink_plug_pkt_fwVersion(char **data);
static int colink_plug_pkt_common(char **data);
static int colink_plug_pkt_network(char **data);
static int colink_plug_pkt_lan(char **data);
static int colink_plug_pkt_mdns(char **data);


#define COLINK_LIGHT_SET_ENTRY(name)     {#name, colink_plug_set_ ## name}
#define COLINK_LIGHT_PKT_ENTRY(name)     {#name, colink_plug_pkt_ ## name}

colink_item_parse_entry_t colink_plug_cmd_map[] = {
    COLINK_LIGHT_SET_ENTRY(switches),
    COLINK_LIGHT_SET_ENTRY(configure),
    COLINK_LIGHT_SET_ENTRY(timers),
    COLINK_LIGHT_SET_ENTRY(alarmType),
    COLINK_LIGHT_SET_ENTRY(sledOnline),
    COLINK_LIGHT_SET_ENTRY(uiActive),
    COLINK_LIGHT_SET_ENTRY(pulses),
    COLINK_LIGHT_SET_ENTRY(oneKwh),
    COLINK_LIGHT_SET_ENTRY(hundredDaysKwh),
    COLINK_LIGHT_SET_ENTRY(h186DaysKwh),
    COLINK_LIGHT_SET_ENTRY(timeZone),
    COLINK_LIGHT_SET_ENTRY(ssid),
    COLINK_LIGHT_SET_ENTRY(TZ),
    COLINK_LIGHT_SET_ENTRY(learnMode),
    COLINK_LIGHT_SET_ENTRY(remoteCtrlList),
    COLINK_LIGHT_SET_ENTRY(swMode),
    COLINK_LIGHT_SET_ENTRY(backlight),
    COLINK_LIGHT_SET_ENTRY(locks),
};

colink_item_pkt_entry_t colink_plug_pkt_map[] = {
    COLINK_LIGHT_PKT_ENTRY(switches),
    COLINK_LIGHT_PKT_ENTRY(configure),
    COLINK_LIGHT_PKT_ENTRY(alarmType),
    COLINK_LIGHT_PKT_ENTRY(sledOnline),
    COLINK_LIGHT_PKT_ENTRY(uiActive),
    COLINK_LIGHT_PKT_ENTRY(pulses),

    COLINK_LIGHT_PKT_ENTRY(oneKwh),
    COLINK_LIGHT_PKT_ENTRY(hundredDaysKwh),
    COLINK_LIGHT_PKT_ENTRY(h186DaysKwh),

    COLINK_LIGHT_PKT_ENTRY(remoteCtrlList),
    COLINK_LIGHT_PKT_ENTRY(swMode),
    COLINK_LIGHT_PKT_ENTRY(backlight),
    COLINK_LIGHT_PKT_ENTRY(locks),

    COLINK_LIGHT_PKT_ENTRY(common),
    COLINK_LIGHT_PKT_ENTRY(fwVersion),
    COLINK_LIGHT_PKT_ENTRY(network),
    COLINK_LIGHT_PKT_ENTRY(lan),
    COLINK_LIGHT_PKT_ENTRY(mdns),
};

#define COLINK_PLUG_CMD_MAP_SIZE  (sizeof(colink_plug_cmd_map)/sizeof(colink_item_parse_entry_t))
#define COLINK_PLUG_PKT_MAP_SIZE  (sizeof(colink_plug_pkt_map)/sizeof(colink_item_pkt_entry_t))


static void colink_plug_parse_swtiches(cJSON *switches, uint8_t *on_off, uint8_t type)
{
    uint8_t plug_num = 0;
    cJSON *dev_item = NULL;
    cJSON *p_switch = NULL;
    cJSON *outlet = NULL;

    plug_num = cJSON_GetArraySize(switches);
    Log_i("plug_num %d", plug_num);
    for (int i = 0; i < plug_num; i++)
    {
        uint8_t outlet_idx = 0;
        dev_item = cJSON_GetArrayItem(switches, i);

        p_switch = cJSON_GetObjectItem(dev_item, "switch");

        outlet = cJSON_GetObjectItem(dev_item, "outlet");
        //Log_i("outlet %d, switch %s", outlet->valueint, p_switch->valuestring);

        outlet_idx = outlet->valueint;
        if(p_switch && outlet && outlet_idx < MAX_PLUG_OUTLET_NUM)
        {
            if(!colinkStrcmp(p_switch->valuestring, "off")) {
                on_off[outlet_idx] = 0;
                if(COLINK_SWITCH_PARSE_TIMERS == type)
                    on_off[outlet_idx] |= 0x02;
            } else if(!colinkStrcmp(p_switch->valuestring, "on")) {
                on_off[outlet_idx] = 1;
                if(COLINK_SWITCH_PARSE_TIMERS == type)
                    on_off[outlet_idx] |= 0x02;
            }
        }
        Log_i("outlet %d,  %d", outlet_idx , on_off[outlet_idx]);
    }
}

static int colink_plug_set_switches(cJSON *obj, char **rsp)
{
    cJSON *switches    = NULL;
    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
    usrPlugState *sta = colink_plug_get_info()->state;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    switches = cJSON_GetObjectItem(obj, "switches");

    for(int i=0; i<MAX_PLUG_OUTLET_NUM; i++) {
        on_off_val[i+2] = sta[i].on_off;
        //Log_i("outlet %d,  %d", i , on_off_val[i]);
    }

    if(COLINK_APP_CMD_NET_UPDATE == g_cmd_src_type)
        on_off_val[0] = COLINK_PLUG_TRIGGER_NET;
    else if(COLINK_APP_CMD_LAN == g_cmd_src_type)
        on_off_val[0] = COLINK_PLUG_TRIGGER_LAN;

    if(switches)
    {
        colink_plug_parse_swtiches(switches, &on_off_val[2], COLINK_SWITCH_PARSE_NORMAL);
        colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
    }
    //colink_plug_pkt_common(rsp);

    return 0;
}

static int colink_plug_set_configure(cJSON *obj, char **rsp)
{
    cJSON *configure = NULL;
    usrPlugState *sta = colink_plug_get_info()->state;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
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
            Log_i("outlet %d, switch %s", outlet->valueint, p_strarup->valuestring);

            outlet_idx = outlet->valueint;
            if(outlet_idx < MAX_PLUG_OUTLET_NUM)
            {
                if(!colinkStrcmp(p_strarup->valuestring, "off"))
                    sta[outlet_idx].startup = COLINK_PLUG_STARTUP_OFF;
                else if(!colinkStrcmp(p_strarup->valuestring, "on"))
                    sta[outlet_idx].startup = COLINK_PLUG_STARTUP_ON;
                else if(!colinkStrcmp(p_strarup->valuestring, "stay"))
                    sta[outlet_idx].startup = COLINK_PLUG_STARTUP_STAY;
            }
        }
        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)sta, sizeof(usrPlugState)*MAX_PLUG_OUTLET_NUM);
    }
    //colink_plug_pkt_common(rsp);
    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_configure(rsp);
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
        Log_e("parse json failed\r\n");
        return -1;
    }
    timers_p = cJSON_GetObjectItem(json_root, "timers");

    if (!timers_p)
    {
        Log_e("no timer item\r\n");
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
        Log_i("timer mid: %s\r\n", mId->valuestring);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "enabled");
        cfg_timer.enable = json_temp_p->valueint;
        Log_i("timer enable: %d\r\n", cfg_timer.enable);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "type");
        if (!colinkStrcmp(json_temp_p->valuestring, "once"))
        {
            Log_i("timer type: once\r\n");
            cfg_timer.type = 0;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");

            timer_delay_p = cJSON_GetObjectItem(timer_do_p, "period");
            timer_switches = cJSON_GetObjectItem(timer_do_p, "switches");
            if(timer_delay_p)
                cfg_timer.delay = timer_delay_p->valueint;
            memset(cfg_timer.on_off, 0, MAX_PLUG_OUTLET_NUM);
            colink_plug_parse_swtiches(timer_switches, cfg_timer.on_off, COLINK_SWITCH_PARSE_TIMERS);
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "repeat"))
        {
            Log_i("timer type: repeat\r\n");
            cfg_timer.type = 1;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");

            timer_switches = cJSON_GetObjectItem(timer_do_p, "switches");
            memset(cfg_timer.on_off, 0, MAX_PLUG_OUTLET_NUM);
            colink_plug_parse_swtiches(timer_switches, cfg_timer.on_off, COLINK_SWITCH_PARSE_TIMERS);
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "duration"))
        {
            cJSON *json_outlet = NULL;
            int s_outlet = 0;
            Log_i("timer type: duration\r\n");
            cfg_timer.type = 2;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            timer_startDo_p = cJSON_GetObjectItem(one_timer_p, "startDo");
            if(timer_do_p) {
                json_outlet = cJSON_GetObjectItem(timer_do_p , "outlet");
                json_temp_p = cJSON_GetObjectItem(timer_do_p , "switch");
            } else if(timer_startDo_p) {
                json_outlet = cJSON_GetObjectItem(timer_startDo_p , "outlet");
                json_temp_p = cJSON_GetObjectItem(timer_startDo_p, "switch");
            }

            if(json_temp_p)
            {
                if(json_outlet) {
                    s_outlet = json_outlet->valueint;
                    s_outlet = s_outlet >= MAX_PLUG_OUTLET_NUM ? 0 : s_outlet;
                }
                memset(cfg_timer.dur[0].on_off, 0, MAX_PLUG_OUTLET_NUM);
                if(!colinkStrcmp(json_temp_p->valuestring, "off"))
                    cfg_timer.dur[0].on_off[s_outlet] = 0 | 0x02;
                else if(!colinkStrcmp(json_temp_p->valuestring, "on"))
                    cfg_timer.dur[0].on_off[s_outlet] = 1 | 0x02;
            }

            Log_i("timer start do: switch %d,%d\r\n", s_outlet,cfg_timer.dur[0].on_off[s_outlet]);
            timer_endDo_p = cJSON_GetObjectItem(one_timer_p, "endDo");
            if(timer_endDo_p)
            {
                json_temp_p = cJSON_GetObjectItem(timer_endDo_p, "switch");
                json_outlet = cJSON_GetObjectItem(timer_endDo_p , "outlet");
                if(json_outlet) {
                    s_outlet = json_outlet->valueint;
                    s_outlet = s_outlet >= MAX_PLUG_OUTLET_NUM ? 0 : s_outlet;
                 }
                if(json_temp_p)
                {
                    memset(cfg_timer.dur[1].on_off, 0, MAX_PLUG_OUTLET_NUM);
                    if(!colinkStrcmp(json_temp_p->valuestring, "off"))
                        cfg_timer.dur[1].on_off[s_outlet] = 0 | 0x02;
                    else if(!colinkStrcmp(json_temp_p->valuestring, "on"))
                        cfg_timer.dur[1].on_off[s_outlet] = 1 | 0x02;
                }
                Log_i("timer end do: switch %d,%d\r\n", s_outlet,cfg_timer.dur[1].on_off[s_outlet]);
            }
        }
        json_temp_p = cJSON_GetObjectItem(one_timer_p, "atLocal");
        colink_light_parse_time(json_temp_p->valuestring, &cfg_timer);
        Log_i("timer at: %d\r\n", cfg_timer.time);

        colink_light_tmr_insert(&cfg_timer);
    }

    colink_light_tmr_save();
    //colink_plug_pkt_common(rsp);

    return 0;
}

static int colink_plug_set_alarmType(cJSON *obj, char **rsp)
{
    cJSON *alarmType = NULL;
    colink_energy_alarm_t * plug_alarm = &get_colink_energy_handle()->alarm;
    cJSON *alarmItem = NULL;
    cJSON *t_min = NULL;
    cJSON *t_max = NULL;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    colink_energy_reset_alarm();

    alarmType = cJSON_GetObjectItem(obj, "alarmType");
    //Log_i("%s", alarmType->valuestring);
    //告警类型字段缺失或非字符串时，保持默认告警配置直接返回，防止空指针解引用
    if(!alarmType || !alarmType->valuestring)
    {
        Log_e("alarmType invalid");
        return -1;
    }
    if(strchr(alarmType->valuestring, 'p')) {
        alarmItem = cJSON_GetObjectItem(obj, "alarmPValue");
        t_min = cJSON_GetArrayItem(alarmItem, 0);
        t_max = cJSON_GetArrayItem(alarmItem, 1);
        if(t_min && t_max) {
            plug_alarm->alarm_pv[0] = t_min->valuedouble;
            plug_alarm->alarm_pv[1] = t_max->valuedouble;
            if(plug_alarm->alarm_pv[0] > 0)
                plug_alarm->alarm_type |= COLINK_ENERGY_ALARM_PV_MIN;
            if(plug_alarm->alarm_pv[1] > 0)
                plug_alarm->alarm_type |= COLINK_ENERGY_ALARM_PV_MAX;
            Log_i("pv min %02f, max %02f", plug_alarm->alarm_pv[0], plug_alarm->alarm_pv[1]);
        }
    }

    if(strchr(alarmType->valuestring, 'c')) {
        alarmItem = cJSON_GetObjectItem(obj, "alarmCValue");
        t_min = cJSON_GetArrayItem(alarmItem, 0);
        t_max = cJSON_GetArrayItem(alarmItem, 1);
        if(t_min && t_max) {
            plug_alarm->alarm_cv[0] = t_min->valuedouble;
            plug_alarm->alarm_cv[1] = t_max->valuedouble;
            if(plug_alarm->alarm_cv[0] > 0)
                plug_alarm->alarm_type |= COLINK_ENERGY_ALARM_CV_MIN;
            if(plug_alarm->alarm_cv[1] > 0)
                plug_alarm->alarm_type |= COLINK_ENERGY_ALARM_CV_MAX;
            Log_i("cv min %02f, max %02f", plug_alarm->alarm_cv[0], plug_alarm->alarm_cv[1]);
        }
    }

    if(strchr(alarmType->valuestring, 'v')) {
        alarmItem = cJSON_GetObjectItem(obj, "alarmVValue");
        t_min = cJSON_GetArrayItem(alarmItem, 0);
        t_max = cJSON_GetArrayItem(alarmItem, 1);
        if(t_min && t_max) {
            plug_alarm->alarm_vv[0] = t_min->valuedouble;
            plug_alarm->alarm_vv[1] = t_max->valuedouble;
            if(plug_alarm->alarm_vv[0] > 0)
                plug_alarm->alarm_type |= COLINK_ENERGY_ALARM_VV_MIN;
            if(plug_alarm->alarm_vv[1] > 0)
                plug_alarm->alarm_type |= COLINK_ENERGY_ALARM_VV_MAX;
            Log_i("vv min %02f, max %02f", plug_alarm->alarm_vv[0], plug_alarm->alarm_vv[1]);
        }
    }

    ln_kv_set((const char *)DEVICE_COLINK_MENERGY_ALARM, (void *)plug_alarm, sizeof(colink_energy_alarm_t));

    //局域网设置时,云端不感知,通过长链接上报同步告警配置到APP/云端
    /*if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        char *alarm_pkt = NULL;
        colink_plug_pkt_alarmType(&alarm_pkt);
        if(alarm_pkt)
        {
            colinkSendUpdate(alarm_pkt);
            OS_Free(alarm_pkt);
        }
    }*/

    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_alarmType(rsp);
    }
    //colink_plug_pkt_common(rsp);

    return 0;
}
static int colink_plug_set_sledOnline(cJSON *obj, char **rsp)
{
    cJSON *sledOnline = NULL;
    //int uiActive_val = 0;
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    sledOnline = cJSON_GetObjectItem(obj, "sledOnline");
    if(!sledOnline)
        return -1;

    if(!colinkStrcmp(sledOnline->valuestring, "off")) {
        p_mcu_drv->cfg.led_online = 0;
        colink_light_set_mode(COLINK_LIGHT_MODE_PLUG_OFF);
    } else if(!colinkStrcmp(sledOnline->valuestring, "on")) {
        p_mcu_drv->cfg.led_online = 1;
        colink_light_set_mode(COLINK_LIGHT_MODE_PLUG_ON);
    }
    Log_e("sledOnline %d\r\n", p_mcu_drv->cfg.led_online);
    ln_kv_set((const char *)DEVICE_COLINK_MCU_CFG, (void *)&p_mcu_drv->cfg, sizeof(mcu_usr_config_t));

    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_sledOnline(rsp);
    }

    return 0;
}

static int colink_plug_set_uiActive(cJSON *obj, char **rsp)
{
    cJSON *uiActive = NULL;
    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    uiActive = cJSON_GetObjectItem(obj, "uiActive");
    if(!uiActive)
        return -1;

    uiActive = cJSON_GetObjectItem(obj, "uiActive");

    get_colink_energy_handle()->ui_active_start = get_colink_mcu_handle()->get_timep();
    get_colink_energy_handle()->ui_active = uiActive->valueint+5;
    get_colink_energy_handle()->ui_active_change = 1;
    Log_i("uiActive_val %d", get_colink_energy_handle()->ui_active);

    colink_plug_pkt_uiActive(rsp);

    return 0;
}

static int colink_plug_set_pulses(cJSON *obj, char **rsp)
{
    cJSON *pulses = NULL;
    usrPlugState *sta = colink_plug_get_info()->state;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    pulses = cJSON_GetObjectItem(obj, "pulses");

    if(pulses)
    {
        uint8_t plug_num = 0;
        cJSON *dev_item = NULL;
        cJSON *pulse = NULL;
        cJSON *outlet = NULL;
        cJSON *width = NULL;
        cJSON *p_switch = NULL;

        plug_num = cJSON_GetArraySize(pulses);
        for (int i = 0; i < plug_num; i++)
        {
            uint8_t outlet_idx = 0;
            dev_item = cJSON_GetArrayItem(pulses, i);

            pulse = cJSON_GetObjectItem(dev_item, "pulse");
            outlet = cJSON_GetObjectItem(dev_item, "outlet");
            width = cJSON_GetObjectItem(dev_item, "width");
            p_switch = cJSON_GetObjectItem(dev_item, "switch");
            Log_i("outlet %d, switch %s", outlet->valueint, pulse->valuestring);
            if(!pulse || !outlet || !width || !p_switch)
                continue;

            outlet_idx = outlet->valueint;
            if(outlet_idx < MAX_PLUG_OUTLET_NUM)
            {
                if(!colinkStrcmp(pulse->valuestring, "off"))
                    sta[outlet_idx].pluse_en = 0;
                else if(!colinkStrcmp(pulse->valuestring, "on"))
                    sta[outlet_idx].pluse_en = 1;

                if(sta[outlet_idx].pluse_en) {
                    if(!colinkStrcmp(p_switch->valuestring, "off"))
                        sta[outlet_idx].pluse_switch = 0;
                    else if(!colinkStrcmp(p_switch->valuestring, "on"))
                        sta[outlet_idx].pluse_switch = 1;

                    sta[outlet_idx].pluse_width = width->valueint;
                }
            }
            sta[outlet_idx].pluse_start = colink_plug_get_info()->timer_count;
        }
        ln_kv_set((const char *)DEVICE_COLINK_PLUG_STATUS, (void *)sta, sizeof(usrPlugState)*MAX_PLUG_OUTLET_NUM);
    }
    //colink_plug_pkt_common(rsp);
    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_pulses(rsp);
    }

    return 0;
}

static uint32_t colink_timestr_to_timestamp(char *time)
{
    struct tm p;
    uint32_t timestamp = 0;
    char *pch;

    //parse time
    pch = strtok(time,"ZT.-:");
    p.tm_year = atoi(pch) - 1900;

    pch = strtok(NULL, "ZT.-:");
    p.tm_mon = atoi(pch) - 1;

    pch = strtok(NULL, "ZT.-:");
    p.tm_mday = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_hour = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_min = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_sec = atoi(pch);

    //update timep
    timestamp = (uint32_t)mktime(&p);

    return timestamp;
}

static int colink_plug_set_oneKwh(cJSON *obj, char **rsp)
{
    cJSON *oneKwh = NULL;
    //cJSON *start = NULL;
    //cJSON *end = NULL;
    colink_energy_env_t *energy_env = get_colink_energy_handle();
    bool is_get = false;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    oneKwh = cJSON_GetObjectItem(obj, "oneKwh");
    //oneKwh字段缺失或非字符串(嵌套对象内无"oneKwh"键/值为数字等)时直接返回，防止空指针解引用
    if(!oneKwh || !oneKwh->valuestring)
    {
        Log_e("oneKwh invalid");
        return -1;
    }
    if(!colinkStrcmp(oneKwh->valuestring, "start")) {
        //start = cJSON_GetObjectItem(obj, "startTime");
        energy_env->record_en = 1;
        energy_env->record_energy = 0;
        //energy_env->record_start_time =  colink_timestr_to_timestamp(start->valuestring);
    } else if(!colinkStrcmp(oneKwh->valuestring, "stop")){
        //end = cJSON_GetObjectItem(obj, "endTime");
        energy_env->record_en = 0;
        energy_env->record_energy = 0;
        //energy_env->record_start_time = 0;
    } else if(!colinkStrcmp(oneKwh->valuestring, "get")) {
        is_get = true;
    }
    Log_i("record_en %d", energy_env->record_en);

    if(!is_get) {
        colink_energy_msg_send(COLINK_ENERGY_MSG_STORE_FORCE, NULL, 0);
        colink_plug_pkt_common(rsp);
    } else {
        colink_plug_pkt_oneKwh(rsp);
    }

    return 0;
}

static int colink_plug_set_hundredDaysKwh(cJSON *obj, char **rsp)
{
    cJSON *p_Kwh = NULL;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    p_Kwh = cJSON_GetObjectItem(obj, "hundredDaysKwh");
    if(!colinkStrcmp(p_Kwh->valuestring, "get"))
        colink_plug_pkt_hundredDaysKwh(rsp);

    return 0;
}

static int colink_plug_set_h186DaysKwh(cJSON *obj, char **rsp)
{
    cJSON *p_Kwh = NULL;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    p_Kwh = cJSON_GetObjectItem(obj, "h186DaysKwh");
    if(!colinkStrcmp(p_Kwh->valuestring, "get"))
        colink_plug_pkt_h186DaysKwh(rsp);

    return 0;
}

static int colink_plug_set_timeZone(cJSON *obj, char **rsp)
{
    cJSON *timeZone = NULL;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    timeZone = cJSON_GetObjectItem(obj, "timeZone");

    get_colink_mcu_handle()->cfg.time_zone = (int)(timeZone->valuedouble*60);
    /*if(get_colink_mcu_handle()->timep)
    {
        if(get_colink_mcu_handle()->time_zone > 0)
            get_colink_mcu_handle()->timep += (uint32_t)(get_colink_mcu_handle()->time_zone * 60 * 60);
        else
            get_colink_mcu_handle()->timep -= (uint32_t)(get_colink_mcu_handle()->time_zone * 60 * 60);
    }*/
    ln_kv_set((const char *)DEVICE_COLINK_MCU_CFG, (void *)&get_colink_mcu_handle()->cfg, sizeof(mcu_usr_config_t));

    Log_i("time_zone %f", get_colink_mcu_handle()->cfg.time_zone);

    //colink_plug_pkt_common(rsp);

    return 0;
}

static int colink_plug_set_ssid(cJSON *obj, char **rsp)
{
    cJSON *ssid = NULL;
    cJSON *password = NULL;
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    ssid = cJSON_GetObjectItem(obj, "ssid");
    password = cJSON_GetObjectItem(obj, "password");

    memset(p_lan->ssid, 0, LAN_SSID_MAX_LEN);
    memset(p_lan->wifi_pwd, 0, LAN_WIFI_PWD_MAX_LEN);
    strcpy(p_lan->ssid, ssid->valuestring);

    p_lan->pXcrypt->decrypt(password->valuestring, p_lan->pXcrypt->iv, p_lan->pXcrypt->pKeyMd5, p_lan->wifi_pwd, LAN_WIFI_PWD_MAX_LEN);
    colink_lan_msg_send(COLINK_LAN_MSG_WIFI_CHANGE, 0, NULL);
    Log_i("ssid=%s,pwd=%s\r\n",p_lan->ssid,p_lan->wifi_pwd);

    //colink_plug_pkt_common(rsp);

    return 0;
}

static int colink_plug_set_TZ(cJSON *obj, char **rsp)
{
    cJSON *tz = NULL;
    cJSON *utc = NULL;
    cJSON *dst = NULL;
    cJSON *offset = NULL;
    cJSON *next_dst = NULL;
    cJSON *next_offset = NULL;
    COLINK_MCU_DRIVER_ADAPTER *mcu_drv =  get_colink_mcu_handle();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    tz = cJSON_GetObjectItem(obj, "TZ");
    if(!tz)
        return -1;
    utc = cJSON_GetObjectItem(tz, "utc");
    get_colink_mcu_handle()->updat_timep(utc->valuestring);
    dst = cJSON_GetObjectItem(tz, "dst");
    offset = cJSON_GetObjectItem(tz, "offset");
    next_dst = cJSON_GetObjectItem(tz, "nextDst");
    next_offset = cJSON_GetObjectItem(tz, "nextOffset");

    mcu_drv->cfg.dst_mode = dst->valueint;
    mcu_drv->cfg.dst_offset = offset->valueint;
    if(next_dst)
        mcu_drv->cfg.dst_next = mcu_drv->utc_to_timep(next_dst->valuestring);
    if(next_offset)
        mcu_drv->cfg.dst_next_offset = next_offset->valueint;

    Log_i("%d, %d, %d, %d\r\n", mcu_drv->cfg.dst_mode, mcu_drv->cfg.dst_offset, mcu_drv->cfg.dst_next, mcu_drv->cfg.dst_next_offset);

    ln_kv_set((const char *)DEVICE_COLINK_MCU_CFG, (void *)&get_colink_mcu_handle()->cfg, sizeof(mcu_usr_config_t));

    return 0;
}

static int colink_plug_set_learnMode(cJSON *obj, char **rsp)
{
    cJSON *learnMode = NULL;
    uint8_t ch = 0;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    learnMode = cJSON_GetObjectItem(obj, "learnMode");
    if(!learnMode)
        return -1;

    ch = learnMode->valueint;
    if(0xff != learnMode->valueint) {
        colink_remote_msg_send(COLINK_REMOTE_MSG_STUDY, &ch, sizeof(ch));
    }

    return 0;
}

static int colink_plug_set_remoteCtrlList(cJSON *obj, char **rsp)
{
    cJSON *remoteCtrlList = NULL;
    cJSON *outlet_item = NULL;
    cJSON *outlet = NULL;
    cJSON *addr = NULL;
    int outlet_num = 0;
    int addr_num = 0;

    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();
    uint8_t remote_dev_num = 0;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    memset(p_remote_drv->remote, 0, sizeof(remote_dev_t)*COLINK_REMOTE_DEV_MAX);

    remoteCtrlList = cJSON_GetObjectItem(obj, "remoteCtrlList");
    outlet_num = cJSON_GetArraySize(remoteCtrlList);
    Log_i("outlet_num %d", outlet_num);
    for (int i = 0; i < outlet_num; i++) {
        outlet_item = cJSON_GetArrayItem(remoteCtrlList, i);
        outlet = cJSON_GetObjectItem(outlet_item, "outlet");
        addr = cJSON_GetObjectItem(outlet_item, "addr");

        addr_num = cJSON_GetArraySize(addr);
        Log_i("addr_num %d", addr_num);
        for (int j=0;j<addr_num;j++) {
            cJSON *addr_item = cJSON_GetArrayItem(addr, j);;
            uint32_t s_addr = 0;
            uint8_t s_ch;

            Log_i("d_addr %s", addr_item->valuestring);
            sscanf(addr_item->valuestring,"%08x%02x", &s_addr, &s_ch);
            Log_i("d_addr %0x,%0x", s_addr, s_ch);
            p_remote_drv->remote[remote_dev_num].en = 1;
            p_remote_drv->remote[remote_dev_num].addr = s_addr;
            p_remote_drv->remote[remote_dev_num].loc_ch = outlet->valueint;
            p_remote_drv->remote[remote_dev_num].rem_ch = s_ch;
            remote_dev_num++;
        }
    }
    p_remote_drv->remote_dev_num = remote_dev_num;
    ln_kv_set((const char *)DEVICE_COLINK_REMOTE_CTL, (void *)p_remote_drv->remote, sizeof(remote_dev_t)*COLINK_REMOTE_DEV_MAX);

    return 0;
}

static int colink_plug_set_swMode(cJSON *obj, char **rsp)
{
    cJSON *swMode = NULL;
    cJSON *swCtrlReverse = NULL;
    //uint8_t remote_dev_num = 0;
    //COLINK_PLUG_DRIVER_ADAPTER *pPlugDrv = colink_plug_get_info();
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }

    swMode = cJSON_GetObjectItem(obj, "swMode");
    swCtrlReverse = cJSON_GetObjectItem(obj, "swCtrlReverse");
    if(swMode && swCtrlReverse) {
        p_mcu_drv->sw_cfg.swMode = swMode->valueint;
        if(!colinkStrcmp(swCtrlReverse->valuestring, "off"))
            p_mcu_drv->sw_cfg.swCtrlReverse = COLINK_SW_TYPE_OFF;
        else if(!colinkStrcmp(swCtrlReverse->valuestring, "on"))
            p_mcu_drv->sw_cfg.swCtrlReverse = COLINK_SW_TYPE_ON;
        ln_kv_set((const char *)DEVICE_COLINK_SW_MODE, (void *)&p_mcu_drv->sw_cfg, sizeof(mcu_sw_cfg_t));
    }
    //colink_plug_pkt_common(rsp);
    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_swMode(rsp);
    }

    return 0;
}

static int colink_plug_set_backlight(cJSON *obj, char **rsp)
{
    cJSON *backlight = NULL;
    COLINK_MCU_DRIVER_ADAPTER *mcu_drv =  get_colink_mcu_handle();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }

    backlight = cJSON_GetObjectItem(obj, "backlight");

    if(backlight) {
        //Log_i("backlight %s\r\n", backlight->valuestring);
        if(!colinkStrcmp(backlight->valuestring, "off"))
            mcu_drv->backlight_en = 0;
        else if(!colinkStrcmp(backlight->valuestring, "on"))
            mcu_drv->backlight_en = 1;
        colink_light_set_backlight(mcu_drv->backlight_en);
        ln_kv_set((const char *)DEVICE_COLINK_BACK_LIGHT, (void *)&mcu_drv->backlight_en, sizeof(uint8_t));
    }
    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_backlight(rsp);
    }

    //colink_plug_pkt_common(rsp);
    return 0;
}

static int colink_plug_set_locks(cJSON *obj, char **rsp)
{
    cJSON *locks = NULL;
    //usrPlugState *sta = colink_plug_get_info()->state;
    COLINK_PLUG_DRIVER_ADAPTER *pPlugDrv = colink_plug_get_info();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    locks = cJSON_GetObjectItem(obj, "locks");

    memset(pPlugDrv->lock, 0, sizeof(usrPlugMutex)*MAX_PLUG_MUTEX_NUM);
    if(locks)
    {
        uint8_t locks_num = 0;
        cJSON *lock_item = NULL;
        cJSON *outlets = NULL;
        cJSON *enabled = NULL;

        locks_num = cJSON_GetArraySize(locks);
        //互锁组数上限保护,防止越界写穿lock数组
        if(locks_num > MAX_PLUG_MUTEX_NUM)
        {
            Log_e("locks num %d overflow\r\n", locks_num);
            locks_num = MAX_PLUG_MUTEX_NUM;
        }
        for (int i = 0; i < locks_num; i++)
        {
            //uint8_t outlet_idx = 0;
            lock_item = cJSON_GetArrayItem(locks, i);
            uint8_t outlets_num = 0;

            outlets = cJSON_GetObjectItem(lock_item, "outlets");
            enabled = cJSON_GetObjectItem(lock_item, "enabled");

            if(!lock_item || !outlets || !enabled)
                continue;

            outlets_num = cJSON_GetArraySize(outlets);
            for (int j = 0; j < outlets_num && pPlugDrv->lock[i].num < MAX_PLUG_OUTLET_NUM; j++)
            {
                cJSON * outlets_item = cJSON_GetArrayItem(outlets, j);
                if(!outlets_item)
                    continue;
                //通道号越界直接丢弃,防止后续按通道号下标访问越界
                if(outlets_item->valueint < 0 || outlets_item->valueint >= MAX_PLUG_OUTLET_NUM)
                {
                    Log_e("lock outlet %d out of range\r\n", outlets_item->valueint);
                    continue;
                }
                pPlugDrv->lock[i].ch[pPlugDrv->lock[i].num] = outlets_item->valueint;
                Log_i("%d,%d,%d\r\n",i,j,pPlugDrv->lock[i].ch[pPlugDrv->lock[i].num]);
                pPlugDrv->lock[i].num++;
            }
            if(!enabled->valueint)
                pPlugDrv->lock[i].num = 0;
        }
        ln_kv_set((const char *)DEVICE_COLINK_PLUG_MUTEX, (void *)pPlugDrv->lock, sizeof(usrPlugMutex)*MAX_PLUG_MUTEX_NUM);
    }
    //colink_plug_pkt_common(rsp);
    if(COLINK_APP_CMD_LAN == g_cmd_src_type && DEVICE_ONLINE == colinkGetNetStatus())
    {
        colink_plug_pkt_locks(rsp);
    }

    return 0;
}


/*-------------------------------------------------------------*/
int colink_plug_pkt_switches(char **data)
{
    cJSON *root = NULL;
    cJSON *switches = NULL;
    cJSON *outlet = NULL;
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }
    switches = cJSON_CreateArray();

    for(int i=0;i<p_plug_drv->max_outlet;i++) {
        outlet = cJSON_CreateObject();
        cJSON_AddNumberToObject(outlet, "outlet", i);
        cJSON_AddStringToObject(outlet, "switch", p_plug_drv->state[i].on_off ? "on" : "off");
        cJSON_AddItemToArray(switches, outlet);
    }
    cJSON_AddItemToObject(root, "switches", switches);

    if(p_plug_drv->plug_trg_type)
        cJSON_AddNumberToObject(root, "triggerType", p_plug_drv->plug_trg_type);

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

int colink_plug_pkt_configure(char **data)
{
    cJSON *root = NULL;
    cJSON *configure = NULL;
    cJSON *outlet = NULL;
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }
    configure = cJSON_CreateArray();

    for(int i=0;i<p_plug_drv->max_outlet;i++) {
        outlet = cJSON_CreateObject();
        cJSON_AddNumberToObject(outlet, "outlet", i);
        switch(p_plug_drv->state[i].startup)
        {
            case COLINK_PLUG_STARTUP_OFF:
                cJSON_AddStringToObject(outlet, "startup", "off");
                break;
            case COLINK_PLUG_STARTUP_ON:
                cJSON_AddStringToObject(outlet, "startup", "on");
                break;
            case COLINK_PLUG_STARTUP_STAY:
                cJSON_AddStringToObject(outlet, "startup", "stay");
                break;
        }
        cJSON_AddItemToArray(configure, outlet);
    }
    cJSON_AddItemToObject(root, "configure", configure);

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

//构造告警阈值数组,如[-1,240]
//阈值按两位小数四舍五入,避免float直接转double后同步出精度噪声(如0.3 -> 0.30000001192092896)
static double colink_alarm_thd_round(float v)
{
    return (double)((int)(v * 100 + ((v >= 0) ? 0.5f : -0.5f))) / 100.0;
}

static cJSON *colink_alarm_threshold_arr(float *thd)
{
    cJSON *arr = cJSON_CreateArray();
    if(arr) {
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(colink_alarm_thd_round(thd[0])));
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(colink_alarm_thd_round(thd[1])));
    }
    return arr;
}

static int colink_plug_pkt_alarmType(char **data)
{
    cJSON *root = NULL;
    char alarm_type_str[4] = {0};
    uint8_t type_idx = 0;
    colink_energy_alarm_t *p_alarm = &get_colink_energy_handle()->alarm;

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_CreateObject failed");
        cJSON_Delete(root);
        return -1;
    }

    //按告警使能位重建alarmType字符串,如"pcv"
    if(p_alarm->alarm_type & (COLINK_ENERGY_ALARM_PV_MIN | COLINK_ENERGY_ALARM_PV_MAX))
        alarm_type_str[type_idx++] = 'p';
    if(p_alarm->alarm_type & (COLINK_ENERGY_ALARM_CV_MIN | COLINK_ENERGY_ALARM_CV_MAX))
        alarm_type_str[type_idx++] = 'c';
    if(p_alarm->alarm_type & (COLINK_ENERGY_ALARM_VV_MIN | COLINK_ENERGY_ALARM_VV_MAX))
        alarm_type_str[type_idx++] = 'v';

    cJSON_AddStringToObject(root, "alarmType", alarm_type_str);
    cJSON_AddItemToObject(root, "alarmVValue", colink_alarm_threshold_arr(p_alarm->alarm_vv));
    cJSON_AddItemToObject(root, "alarmCValue", colink_alarm_threshold_arr(p_alarm->alarm_cv));
    cJSON_AddItemToObject(root, "alarmPValue", colink_alarm_threshold_arr(p_alarm->alarm_pv));

    *data = cJSON_PrintUnformatted(root);
    if(*data)
        Log_i("json packet [%s]", *data);
    else
        Log_e("cJSON_PrintUnformatted failed");

    cJSON_Delete(root);

    return 0;
}


static int colink_plug_pkt_sledOnline(char **data)
{
    cJSON *root = NULL;
    //cJSON *sledOnline = NULL;
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    cJSON_AddStringToObject(root, "sledOnline", p_mcu_drv->cfg.led_online ? "on":"off");
    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_uiActive(char **data)
{
    cJSON *root = NULL;
    colink_energy_env_t *pMerengy = get_colink_energy_handle();

    char tmp_str[20] = {0};
    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    memset(tmp_str, 0, sizeof(tmp_str));
    sprintf(tmp_str,"%.2f", pMerengy->info.p_val);
    cJSON_AddStringToObject(root, "power", tmp_str);
    memset(tmp_str, 0, sizeof(tmp_str));
    sprintf(tmp_str,"%.2f", pMerengy->info.v_val * pMerengy->info.c_val);
    cJSON_AddStringToObject(root, "appPower", tmp_str);
    memset(tmp_str, 0, sizeof(tmp_str));
    sprintf(tmp_str,"%.2f", sqrt(pow(pMerengy->info.v_val * pMerengy->info.c_val, 2) - pow(pMerengy->info.p_val, 2)));
    cJSON_AddStringToObject(root, "reactPower", tmp_str);

    memset(tmp_str, 0, sizeof(tmp_str));
    sprintf(tmp_str, "%.2f", pMerengy->info.v_val);
    cJSON_AddStringToObject(root, "voltage", tmp_str);
    memset(tmp_str, 0, sizeof(tmp_str));
    sprintf(tmp_str, "%.2f", pMerengy->info.c_val);
    cJSON_AddStringToObject(root, "current", tmp_str);
    memset(tmp_str, 0, sizeof(tmp_str));
    sprintf(tmp_str, "%.2f", pMerengy->day_energy);
    cJSON_AddStringToObject(root, "dayKwh", tmp_str);
    cJSON_AddNumberToObject(root, "dayWorkTime", pMerengy->day_work_time/60);

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_pulses(char **data)
{
    cJSON *root = NULL;
    cJSON *pulses = NULL;
    cJSON *outlet = NULL;
    COLINK_PLUG_DRIVER_ADAPTER *p_plug_drv = colink_plug_get_info();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }
    pulses = cJSON_CreateArray();

    for(int i=0;i<p_plug_drv->max_outlet;i++) {
        outlet = cJSON_CreateObject();
        cJSON_AddStringToObject(outlet, "pulse", p_plug_drv->state[i].pluse_en ? "on" : "off");
        cJSON_AddStringToObject(outlet, "switch", p_plug_drv->state[i].pluse_switch ? "on" : "off");
        cJSON_AddNumberToObject(outlet, "width", p_plug_drv->state[i].pluse_width);
        cJSON_AddNumberToObject(outlet, "outlet", i);

        cJSON_AddItemToArray(pulses, outlet);
    }
    cJSON_AddItemToObject(root, "pulses", pulses);

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_oneKwh(char **data)
{
    cJSON *root = NULL;
    //cJSON *oneKwh = NULL;
    colink_energy_env_t *energy_env = get_colink_energy_handle();
    char oneKwhVal[10] = {0};

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    sprintf(oneKwhVal, "%.2f", energy_env->record_energy);
#if 0
    cJSON_AddNumberToObject(root, "error", 0);

    oneKwh = cJSON_CreateObject();
    cJSON_AddStringToObject(oneKwh, "oneKwhData", oneKwhVal);
    cJSON_AddItemToObject(root, "config", oneKwh);
#else
    cJSON_AddStringToObject(root, "oneKwhData", oneKwhVal);
#endif

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_hundredDaysKwh(char **data)
{
    cJSON *root = NULL;
    //cJSON *Kwh = NULL;
    char *Kwh_str = NULL;

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    colink_energy_get_history_Kwh(COLINK_ENERGY_HOSTORY_H100DAYS, &Kwh_str);
#if 0
    cJSON_AddNumberToObject(root, "error", 0);

    if(Kwh_str)
    {
        Kwh = cJSON_CreateObject();
        cJSON_AddStringToObject(Kwh, "hundredDaysKwhData", Kwh_str);
        cJSON_AddItemToObject(root, "config", Kwh);
        OS_Free(Kwh_str);
    }
#else
    cJSON_AddStringToObject(root, "hundredDaysKwhData", Kwh_str);
    OS_Free(Kwh_str);
#endif
    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_h186DaysKwh(char **data)
{
    cJSON *root = NULL;
    //cJSON *Kwh = NULL;
    char *Kwh_str = NULL;

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    colink_energy_get_history_Kwh(COLINK_ENERGY_HOSTORY_H186DAYS, &Kwh_str);
#if 0
    cJSON_AddNumberToObject(root, "error", 0);

    if(Kwh_str)
    {
        Kwh = cJSON_CreateObject();
        cJSON_AddStringToObject(Kwh, "h186DaysKwhData", Kwh_str);
        cJSON_AddItemToObject(root, "config", Kwh);
        OS_Free(Kwh_str);
    }
#else
    cJSON_AddStringToObject(root, "h186DaysKwhData", Kwh_str);
    OS_Free(Kwh_str);
#endif

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_remoteCtrlList(char **data)
{
    cJSON *root = NULL;
    cJSON *remoteCtrl = NULL;
    COLINK_PLUG_DRIVER_ADAPTER *pPlug = colink_plug_get_info();
    COLINK_REMOTE_DRIVER_ADAPTER *p_rem_drv = colink_remote_get_info();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }
    remoteCtrl = cJSON_CreateArray();

    for(int i=0;i<pPlug->max_outlet;i++) {
        cJSON *outlet = cJSON_CreateObject();
        cJSON *addr = cJSON_CreateArray();
        for(int j=0;j<p_rem_drv->remote_dev_num;j++) {
            char tmp[10] = {0};
            if(p_rem_drv->remote[j].en && i == p_rem_drv->remote[j].loc_ch) {
                sprintf(tmp, "%08x%02x",p_rem_drv->remote[j].addr, p_rem_drv->remote[j].rem_ch);
                cJSON_AddItemToArray(addr,cJSON_CreateString(tmp));
            }
        }

        cJSON_AddNumberToObject(outlet, "outlet", i);
        cJSON_AddItemToObject(outlet, "addr", addr);
        cJSON_AddItemToArray(remoteCtrl, outlet);
    }
    cJSON_AddItemToObject(root, "remoteCtrlList", remoteCtrl);

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_swMode(char **data)
{
    cJSON *root = NULL;
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_CreateObject failed");
        cJSON_Delete(root);
        return -1;
    }

    cJSON_AddNumberToObject(root, "swMode", p_mcu_drv->sw_cfg.swMode);
    cJSON_AddStringToObject(root, "swCtrlReverse", (COLINK_SW_TYPE_ON == p_mcu_drv->sw_cfg.swCtrlReverse) ? "on" : "off");

    *data = cJSON_PrintUnformatted(root);
    if(*data)
        Log_i("json packet [%s]", *data);
    else
        Log_e("cJSON_PrintUnformatted failed");

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_backlight(char **data)
{
    cJSON *root = NULL;
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_CreateObject failed");
        cJSON_Delete(root);
        return -1;
    }

    cJSON_AddStringToObject(root, "backlight", p_mcu_drv->backlight_en ? "on" : "off");

    *data = cJSON_PrintUnformatted(root);
    if(*data)
        Log_i("json packet [%s]", *data);
    else
        Log_e("cJSON_PrintUnformatted failed");

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_locks(char **data)
{
    cJSON *root = NULL;
    cJSON *locks = NULL;
    COLINK_PLUG_DRIVER_ADAPTER *pPlugDrv = colink_plug_get_info();

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_CreateObject failed");
        cJSON_Delete(root);
        return -1;
    }
    locks = cJSON_CreateArray();

    for (int i = 0; i < MAX_PLUG_MUTEX_NUM; i++)
    {
        //num为0的组为未使能或空的互锁组,不组包
        if (0 == pPlugDrv->lock[i].num)
            continue;

        cJSON *lock_item = cJSON_CreateObject();
        cJSON *outlets = cJSON_CreateArray();
        for (int j = 0; j < pPlugDrv->lock[i].num; j++)
            cJSON_AddItemToArray(outlets, cJSON_CreateNumber(pPlugDrv->lock[i].ch[j]));

        cJSON_AddItemToObject(lock_item, "outlets", outlets);
        cJSON_AddNumberToObject(lock_item, "enabled", 1);
        cJSON_AddItemToArray(locks, lock_item);
    }
    cJSON_AddItemToObject(root, "locks", locks);

    *data = cJSON_PrintUnformatted(root);
    if(*data)
        Log_i("json packet [%s]", *data);
    else
        Log_e("cJSON_PrintUnformatted failed");

    cJSON_Delete(root);

    return 0;
}

int colink_plug_pkt_fwVersion(char **data)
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

    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_common(char **data)
{
    cJSON *root = NULL;

    root = cJSON_CreateObject();
    if (!root)
    {
        Log_e("cJSON_PrintUnformatted failed");
        cJSON_Delete(root);
        return -1;
    }

    cJSON_AddNumberToObject(root, "error", 0);
    *data = cJSON_PrintUnformatted(root);

    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_network(char **data)
{
    cJSON *root = NULL;
    cJSON *switches = NULL;
    cJSON *pulses = NULL;
    cJSON *configure = NULL;
    //char *val_str = NULL;
    COLINK_MCU_DRIVER_ADAPTER *pMcu =  get_colink_mcu_handle();
    COLINK_WIFI_DRIVER_ADAPTER *pWifi = get_colink_wifi_handle();
    colink_energy_env_t *pMerengy = get_colink_energy_handle();
    COLINK_PLUG_DRIVER_ADAPTER *pPlug = colink_plug_get_info();

    char *ssid = NULL;
    uint8_t *bssid = NULL;

    char tmp_str[20] = {0};
    int8_t rssi = 0;
    uint8_t type_idx = 0;

    root = cJSON_CreateObject();
    if(!root)
        return -1;

    switches = cJSON_CreateArray();
    pulses = cJSON_CreateArray();
    configure = cJSON_CreateArray();

    for(int i=0;i<pPlug->max_outlet;i++) {
        cJSON *p_switch = cJSON_CreateObject();
        cJSON *p_pluse = cJSON_CreateObject();
        cJSON *p_config = cJSON_CreateObject();
        cJSON_AddNumberToObject(p_switch, "outlet", i);
        cJSON_AddStringToObject(p_switch, "switch", pPlug->state[i].on_off ? "on" : "off");
        cJSON_AddItemToArray(switches, p_switch);

        cJSON_AddStringToObject(p_pluse, "pulse", pPlug->state[i].pluse_en ? "on" : "off");
        cJSON_AddStringToObject(p_pluse, "switch", pPlug->state[i].pluse_switch ? "on" : "off");
        cJSON_AddNumberToObject(p_pluse, "width", pPlug->state[i].pluse_width);
        cJSON_AddNumberToObject(p_pluse, "outlet", i);
        cJSON_AddItemToArray(pulses, p_pluse);

        cJSON_AddNumberToObject(p_config, "outlet", i);
        cJSON_AddStringToObject(p_config, "startup", g_startup_str_val[pPlug->state[i].startup]);
        cJSON_AddItemToArray(configure, p_config);
    }
    cJSON_AddItemToObject(root, "switches", switches);
    cJSON_AddItemToObject(root, "pulses",  pulses);
    cJSON_AddItemToObject(root, "configure", configure);

    cJSON_AddStringToObject(root, "sledOnline", pMcu->cfg.led_online ? "on" : "off");
    cJSON_AddStringToObject(root, "fwVersion", COLINK_FW_VERSION);
    wifi_sta_get_rssi(&rssi);
    cJSON_AddNumberToObject(root, "rssi", rssi);
    if(WIFI_ERR_NONE != wifi_get_sta_conn_info((const char**)&ssid, (const uint8_t**)&bssid)
            || NULL == ssid || NULL == bssid) {
        //获取失败时回退到wifi适配器里保存的连接信息
        ssid = pWifi->ssid_buf();
        bssid = pWifi->bssid_buf();
    }
    cJSON_AddStringToObject(root, "ssid", ssid);
    sprintf(tmp_str,"%02x:%02x:%02x:%02x:%02x:%02x", bssid[0],bssid[1],bssid[2],bssid[3],bssid[4],bssid[5]);
    cJSON_AddStringToObject(root, "bssid", tmp_str);

    if(COLINK_DEV_TYPE_MPS == get_colink_usr_cfg()->type)
    {
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.p_val);
        cJSON_AddStringToObject(root, "power", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.v_val * pMerengy->info.c_val);
        cJSON_AddStringToObject(root, "appPower", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", sqrt(pow(pMerengy->info.v_val * pMerengy->info.c_val, 2) - pow(pMerengy->info.p_val, 2)));
        cJSON_AddStringToObject(root, "reactPower", tmp_str);

        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.v_val);
        cJSON_AddStringToObject(root, "voltage", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.c_val);
        cJSON_AddStringToObject(root, "current", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->day_energy);
        cJSON_AddStringToObject(root, "dayKwh", tmp_str);
        cJSON_AddNumberToObject(root, "dayWorkTime", pMerengy->day_work_time/60);

        memset(tmp_str, 0, sizeof(tmp_str));
        if(pMerengy->alarm.alarm_type & (COLINK_ENERGY_ALARM_PV_MIN | COLINK_ENERGY_ALARM_PV_MAX))
            tmp_str[type_idx++] = 'p';
        if(pMerengy->alarm.alarm_type & (COLINK_ENERGY_ALARM_CV_MIN | COLINK_ENERGY_ALARM_CV_MAX))
            tmp_str[type_idx++] = 'c';
        if(pMerengy->alarm.alarm_type & (COLINK_ENERGY_ALARM_VV_MIN | COLINK_ENERGY_ALARM_VV_MAX))
            tmp_str[type_idx++] = 'v';

        cJSON_AddStringToObject(root, "alarmType", tmp_str);
        cJSON_AddItemToObject(root, "alarmVValue", colink_alarm_threshold_arr(pMerengy->alarm.alarm_vv));
        cJSON_AddItemToObject(root, "alarmCValue", colink_alarm_threshold_arr(pMerengy->alarm.alarm_cv));
        cJSON_AddItemToObject(root, "alarmPValue", colink_alarm_threshold_arr(pMerengy->alarm.alarm_pv));
    }

    if(COLINK_DEV_TYPE_SW_ONOFF == get_colink_usr_cfg()->type) {
        cJSON *locks = cJSON_CreateArray();
        //uint8_t add_lock = 0;

        if(pMcu->backlight_en)
            cJSON_AddStringToObject(root, "backlight", "on");
        else
            cJSON_AddStringToObject(root, "backlight", "off");

        for(int i=0;i<MAX_PLUG_MUTEX_NUM;i++) {
            if(pPlug->lock[i].num) {
                cJSON *locks_item = cJSON_CreateObject();
                cJSON *outlets_arr = cJSON_CreateArray();
                for(int j=0;j<pPlug->lock[i].num;j++){
                    cJSON_AddItemToArray(outlets_arr, cJSON_CreateNumber(pPlug->lock[i].ch[j]));
                }
                cJSON_AddItemToObject(locks_item, "outlets", outlets_arr);
                cJSON_AddNumberToObject(locks_item, "enabled", 1);
                cJSON_AddItemToArray(locks, locks_item);
                //add_lock = 1;
            }
        }
        cJSON_AddItemToObject(root, "locks", locks);
        /*if(add_lock) {
            cJSON_AddItemToObject(root, "locks", locks);
        } else {
            cJSON_Delete(locks);
        }*/

        /*cJSON_AddNumberToObject(root, "swMode", pMcu->sw_cfg.swMode);
        if(pMcu->sw_cfg.swCtrlReverse)
            cJSON_AddStringToObject(root, "swCtrlReverse", "on");
        else
            cJSON_AddStringToObject(root, "swCtrlReverse", "off");*/
    }
    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_lan(char **data)
{
    cJSON *root = NULL;
    //cJSON *data_payload = NULL;
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();
    uint8_t  cipher[64];
    size_t olen = 0;
    char * rsp_data = NULL;
    char * rsp_data_encrypt = NULL;

    root = cJSON_CreateObject();
    if(!root)
        return -1;

    mbedtls_base64_encode(cipher, 64, &olen, p_lan->pXcrypt->iv, AES_CBC_IV_LENGTH);

    cJSON_AddNumberToObject(root, "seq", p_lan->seq++);
    cJSON_AddStringToObject(root, "sequence", p_lan->remote_seq);
    cJSON_AddBoolToObject(root, "encrypt", p_lan->encrypt);
    cJSON_AddStringToObject(root, "iv", cipher);
    cJSON_AddNumberToObject(root, "error", 0);

    if(COLINK_DEV_TYPE_MPS == get_colink_usr_cfg()->type)
    {
#if 1
        if(strstr(p_lan->uri, "hundredDaysKwh")) {
            cJSON *Kwh = cJSON_CreateObject();
            colink_energy_get_history_Kwh(COLINK_ENERGY_HOSTORY_H100DAYS, &rsp_data);
            cJSON_AddStringToObject(Kwh, "hundredDaysKwhData", rsp_data);
            cJSON_AddItemToObject(root, "config", Kwh);
        } else if(strstr(p_lan->uri, "h186DaysKwh")) {
            cJSON *Kwh = cJSON_CreateObject();
            colink_energy_get_history_Kwh(COLINK_ENERGY_HOSTORY_H186DAYS, &rsp_data);
            cJSON_AddStringToObject(Kwh, "h186DaysKwhData", rsp_data);
            cJSON_AddItemToObject(root, "config", Kwh);
        }
#else
        LN_COLINK_MALLOC(rsp_data_encrypt, AES_CBC_DST_BUF_LENGTH*2, 0);
        if(strstr(p_lan->uri, "hundredDaysKwh") || strstr(p_lan->uri, "h186DaysKwh"))
        {
            cJSON *Kwh = NULL;
            char *Kwh_history = NULL;
            data_payload = cJSON_CreateObject();
            if(strstr(p_lan->uri, "hundredDaysKwh")) {
                Kwh = cJSON_CreateObject();
                colink_energy_get_history_Kwh(COLINK_ENERGY_HOSTORY_H100DAYS, &Kwh_history);
                cJSON_AddStringToObject(Kwh, "hundredDaysKwhData", Kwh_history);
            } else if(strstr(p_lan->uri, "h186DaysKwh")) {
                Kwh = cJSON_CreateObject();
                colink_energy_get_history_Kwh(COLINK_ENERGY_HOSTORY_H186DAYS, &Kwh_history);
                cJSON_AddStringToObject(Kwh, "h186DaysKwhData", Kwh_history);
            }
            cJSON_AddItemToObject(data_payload, "config", Kwh);
            OS_Free(Kwh_history);
            rsp_data = cJSON_PrintUnformatted(data_payload);
            Log_i("rsp_data [%s]", rsp_data);
        } else {
        }

        if(rsp_data) {
            if(p_lan->encrypt) {
                p_lan->pXcrypt->encrypt(rsp_data, p_lan->pXcrypt->iv, p_lan->pXcrypt->pKeyMd5, rsp_data_encrypt, AES_CBC_DST_BUF_LENGTH*2);
            } else {
                strcpy(rsp_data_encrypt, rsp_data);
            }
            hexdump(LOG_LVL_INFO, "[colink_plug_pkt_lan md5]", (void *)p_lan->pXcrypt->pKeyMd5, 16);

            memset(rsp_data, 0, 1024);
            p_lan->pXcrypt->decrypt(rsp_data_encrypt, p_lan->pXcrypt->iv, p_lan->pXcrypt->pKeyMd5, rsp_data, AES_CBC_DST_BUF_LENGTH);
            Log_i("rsp_data [%s]", rsp_data);

            cJSON_AddItemToObject(root, "data", rsp_data_encrypt);
        }
#endif
    }
    LN_COLINK_FREE(rsp_data);
    LN_COLINK_FREE(rsp_data_encrypt);

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

static int colink_plug_pkt_mdns(char **data)
{
    cJSON *root = NULL;
    cJSON *switches = NULL;
    //cJSON *pulses = NULL;
    //cJSON *configure = NULL;
    //char *val_str = NULL;
    //COLINK_MCU_DRIVER_ADAPTER *pMcu =  get_colink_mcu_handle();
    COLINK_WIFI_DRIVER_ADAPTER *pWifi = get_colink_wifi_handle();
    colink_energy_env_t *pMerengy = get_colink_energy_handle();
    COLINK_PLUG_DRIVER_ADAPTER *pPlug = colink_plug_get_info();

    char *ssid = NULL;
    uint8_t *bssid = NULL;

    char tmp_str[20] = {0};
    int8_t rssi = 0;
    //uint8_t type_idx = 0;

    root = cJSON_CreateObject();
    if(!root)
        return -1;

    switches = cJSON_CreateArray();
    for(int i=0;i<pPlug->max_outlet;i++) {
        cJSON *p_switch = cJSON_CreateObject();
        cJSON_AddNumberToObject(p_switch, "outlet", i);
        cJSON_AddStringToObject(p_switch, "switch", pPlug->state[i].on_off ? "on" : "off");
        cJSON_AddItemToArray(switches, p_switch);

    }
    cJSON_AddItemToObject(root, "switches", switches);

    cJSON_AddStringToObject(root, "fwVersion", COLINK_FW_VERSION);
    wifi_sta_get_rssi(&rssi);
    cJSON_AddNumberToObject(root, "rssi", rssi);

    if(WIFI_ERR_NONE != wifi_get_sta_conn_info((const char**)&ssid, (const uint8_t**)&bssid)
            || NULL == ssid || NULL == bssid) {
        //获取失败时回退到wifi适配器里保存的连接信息
        ssid = pWifi->ssid_buf();
        bssid = pWifi->bssid_buf();
    }
    cJSON_AddStringToObject(root, "ssid", ssid);
    sprintf(tmp_str,"%02x:%02x:%02x:%02x:%02x:%02x", bssid[0],bssid[1],bssid[2],bssid[3],bssid[4],bssid[5]);
    cJSON_AddStringToObject(root, "bssid", tmp_str);

    if(COLINK_DEV_TYPE_MPS == get_colink_usr_cfg()->type)
    {
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.p_val);
        cJSON_AddStringToObject(root, "power", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.v_val * pMerengy->info.c_val);
        cJSON_AddStringToObject(root, "appPower", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", sqrt(pow(pMerengy->info.v_val * pMerengy->info.c_val, 2) - pow(pMerengy->info.p_val, 2)));
        cJSON_AddStringToObject(root, "reactPower", tmp_str);

        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.v_val);
        cJSON_AddStringToObject(root, "voltage", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->info.c_val);
        cJSON_AddStringToObject(root, "current", tmp_str);
        memset(tmp_str, 0, sizeof(tmp_str));
        sprintf(tmp_str,"%.2f", pMerengy->day_energy);
        cJSON_AddStringToObject(root, "dayKwh", tmp_str);
        cJSON_AddNumberToObject(root, "dayWorkTime", pMerengy->day_work_time/60);
    }

    *data = cJSON_PrintUnformatted(root);
    Log_i("json packet [%s]", *data);

    cJSON_Delete(root);

    return 0;
}

int colink_cmd_json_parse(char *data, char *seq, uint8_t type)
{
    cJSON *json_root = NULL;
    cJSON *item_obj = NULL;
    char * rsp = NULL;

    os_printf("colink_cmd_json_parse [%s]", data);
    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    g_cmd_src_type = type;

    for(int i=0; i < COLINK_PLUG_CMD_MAP_SIZE; i++)
    {
        item_obj = cJSON_GetObjectItem(json_root, colink_plug_cmd_map[i].item);
        if (item_obj)
        {
            Log_i("item [%s] handle", colink_plug_cmd_map[i].item);
            //同一报文命中多个item时，释放上一个handler已生成的应答，避免被覆盖后泄漏(应答以最后一个handler为准)
            if(rsp)
            {
                OS_Free(rsp);
                rsp = NULL;
            }
            colink_plug_cmd_map[i].func_entry(json_root, &rsp);
            //break;
        }
    }

    cJSON_Delete(json_root);

    Log_i("type %d, rsp %p", type, rsp);

    if(COLINK_APP_CMD_NET_UPDATE == type) {
        if(!rsp)
            colink_plug_pkt_common(&rsp);
        colinkSendResponse(rsp);
    } else if(COLINK_APP_CMD_LAN == type) {
        if(rsp && DEVICE_ONLINE == colinkGetNetStatus())
            colinkSendUpdate(rsp);
    } else if(COLINK_APP_CMD_NET_PWR_GET == type) {
        if(rsp)
            colinkResponsePowerData(rsp, seq);
    }

    if(rsp)
        OS_Free(rsp);
    g_cmd_src_type = COLINK_APP_CMD_UNKNOWN;

    return 0;
}

int colink_power_data_json_parse(char *data, char *seq)
{
    cJSON *json_root = NULL;
    cJSON *get_power = NULL;
    char * rsp = NULL;

    os_printf("colink_cmd_json_parse [%s]", data);
    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    get_power = cJSON_GetObjectItem(json_root, "hundredDaysKwh");
    if(get_power) {
        colink_plug_pkt_hundredDaysKwh(&rsp);
    } else {
        get_power = cJSON_GetObjectItem(json_root, "h186DaysKwh");
        if(get_power)
            colink_plug_pkt_h186DaysKwh(&rsp);
    }
    if(rsp) {
        int32_t ret = 0;
        ret = colinkResponsePowerData(rsp, seq);
        Log_i("ret = %d, rsp %s", ret, rsp);
        OS_Free(rsp);
    }

    cJSON_Delete(json_root);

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
    int data_payload_decrypt_len = 0;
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
    if(p_lan->encrypt) {
        size_t olen = 0;
        uint8_t iv_val[16];
        mbedtls_base64_decode(iv_val, 16, &olen, iv->valuestring, strlen(iv->valuestring));
        p_lan->pXcrypt->decrypt(data_payload->valuestring, iv_val, p_lan->pXcrypt->pKeyMd5, data_payload_decrypt, AES_CBC_DST_BUF_LENGTH);
        //hexdump(LOG_LVL_INFO, "[lan]", (void *)data_payload_decrypt, 64);
    } else {
        strcpy(data_payload_decrypt, data_payload->valuestring);
    }
    data_payload_decrypt_len = strlen(data_payload_decrypt);
    data_payload_decrypt[data_payload_decrypt_len] = '\0';
    LOG(LOG_LVL_INFO, "data_payload_decrypt: %s\r\n", data_payload_decrypt);

    LOG(LOG_LVL_INFO, "uri: %s\r\n", p_lan->uri);
    if(strstr(p_lan->uri, "encrypt")) {
        if(strstr(data_payload_decrypt, "false"))
            p_lan->encrypt = 0;
        else if(strstr(data_payload_decrypt, "true"))
            p_lan->encrypt = 1;
    } else if(strstr(p_lan->uri, "wifi")) {
        cJSON *json_data = NULL;
        cJSON *ssid = NULL;
        cJSON *password = NULL;
        json_data = cJSON_Parse(data_payload_decrypt);
        ssid = cJSON_GetObjectItem(json_root, "ssid");
        password = cJSON_GetObjectItem(json_root, "password");
        memset(p_lan->ssid, 0, LAN_SSID_MAX_LEN);
        memset(p_lan->wifi_pwd, 0, LAN_WIFI_PWD_MAX_LEN);
        strcpy(p_lan->ssid, ssid->valuestring);
        strcpy(p_lan->wifi_pwd, password->valuestring);
        cJSON_Delete(json_data);
        colink_lan_msg_send(COLINK_LAN_MSG_WIFI_CHANGE, 0, NULL);
    } else if(strstr(p_lan->uri, "password")){
        cJSON *json_data = NULL;
        cJSON *oldPassword = NULL;
        cJSON *NewPassword = NULL;
        json_data = cJSON_Parse(data_payload_decrypt);
        oldPassword = cJSON_GetObjectItem(json_root, "oldPassword");
        NewPassword = cJSON_GetObjectItem(json_root, "NewPassword");
        strcpy(p_lan->usr_pwd, NewPassword->valuestring);
        cJSON_Delete(json_data);
    } else {
        colink_cmd_json_parse(data_payload_decrypt, NULL, COLINK_APP_CMD_LAN);
    }

    LN_COLINK_FREE(data_payload_decrypt);

    cJSON_Delete(json_root);

    return 0;
}

int colink_cmd_json_packet(char *cmd, char **data)
{
    for(int i=0; i < COLINK_PLUG_PKT_MAP_SIZE; i++)
    {
        if(!strcmp(cmd, colink_plug_pkt_map[i].item))
        {
            Log_i("item [%s] handle", colink_plug_pkt_map[i].item);
            colink_plug_pkt_map[i].func_entry(data);
            break;
        }
    }

    return 0;
}


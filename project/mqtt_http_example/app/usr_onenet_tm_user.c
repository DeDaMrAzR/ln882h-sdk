/**
 * @file usr_onenet_tm_user.c
 * @brief 设备物模型属性点实现(复刻 OneNET 平台生成的 tm_user.c 全部属性点)。
 *
 * 读/写回调为 static(仅本文件内的属性表引用)；notify 为外部可见，供 usr_app 主动上报。
 * usr_app 通过 tm_user_set_measurements() 周期刷新测量量，并按需调用 *_notify()。
 */

#include "usr_onenet_tm_user.h"
#include "onenet.h"

#include "utils/debug/log.h"
#include <string.h>

/*===========================================================================*/
/* 本地业务状态(读回调读它，写回调写它)                                       */
/*===========================================================================*/
#define TM_STR_LEN  32

static const char *g_oneos_ver         = "ln882h_mqtt_http_v1";
static float32_t   g_voltage           = 220.0f;
static float32_t   g_current           = 0.0f;
static float32_t   g_power             = 0.0f;
static float32_t   g_power_consumption = 0.0f;
static boolean     g_switch            = 0;
static boolean     g_child_lock        = 0;
static boolean     g_overcharge_enable = 0;
static boolean     g_remote_enable     = 0;
static boolean     g_switch_ch1        = 0;
static boolean     g_switch_ch2        = 0;
static int32_t     g_fault             = 0;
static int32_t     g_light_mode        = 0;
static int32_t     g_relay_status      = 0;
static char        g_cycle_timer[TM_STR_LEN]    = {0};
static char        g_random_timer[TM_STR_LEN]   = {0};
static char        g_switch_inching[TM_STR_LEN] = {0};

void tm_user_set_measurements(float32_t voltage, float32_t current,
                              float32_t power, float32_t power_consumption)
{
    g_voltage           = voltage;
    g_current           = current;
    g_power             = power;
    g_power_consumption = power_consumption;
}

/*===========================================================================*/
/* 读回调                                                                     */
/*===========================================================================*/
static int32_t tm_prop_$OneNET_OneOS_VERSION_rd_cb(void *data)
{
    void *structure = tm_data_struct_create();
    tm_data_struct_set_string(structure, "OneNET_OneOS_VERSION", g_oneos_ver);
    tm_data_struct_set_data(data, "$OneNET_OneOS_VERSION", structure);
    return 0;
}
static int32_t tm_prop_Current_rd_cb(void *data)           { return tm_data_set_float(data, "Current", g_current, 0); }
static int32_t tm_prop_Power_rd_cb(void *data)             { return tm_data_set_float(data, "Power", g_power, 0); }
static int32_t tm_prop_PowerConsumption_rd_cb(void *data)  { return tm_data_set_float(data, "PowerConsumption", g_power_consumption, 0); }
static int32_t tm_prop_Switch_rd_cb(void *data)            { return tm_data_set_bool(data, "Switch", g_switch, 0); }
static int32_t tm_prop_Voltage_rd_cb(void *data)           { return tm_data_set_float(data, "Voltage", g_voltage, 0); }
static int32_t tm_prop_child_lock_rd_cb(void *data)        { return tm_data_set_bool(data, "child_lock", g_child_lock, 0); }
static int32_t tm_prop_cycle_timer_rd_cb(void *data)       { return tm_data_set_string(data, "cycle_timer", g_cycle_timer, 0); }
static int32_t tm_prop_fault_rd_cb(void *data)             { return tm_data_set_enum(data, "fault", g_fault, 0); }
static int32_t tm_prop_light_mode_rd_cb(void *data)        { return tm_data_set_enum(data, "light_mode", g_light_mode, 0); }
static int32_t tm_prop_overcharge_enable_rd_cb(void *data) { return tm_data_set_bool(data, "overcharge_enable", g_overcharge_enable, 0); }
static int32_t tm_prop_random_timer_rd_cb(void *data)      { return tm_data_set_string(data, "random_timer", g_random_timer, 0); }
static int32_t tm_prop_relay_status_rd_cb(void *data)      { return tm_data_set_enum(data, "relay_status", g_relay_status, 0); }
static int32_t tm_prop_remote_enable_rd_cb(void *data)     { return tm_data_set_bool(data, "remote_enable", g_remote_enable, 0); }
static int32_t tm_prop_switch_ch1_rd_cb(void *data)        { return tm_data_set_bool(data, "switch_ch1", g_switch_ch1, 0); }
static int32_t tm_prop_switch_ch2_rd_cb(void *data)        { return tm_data_set_bool(data, "switch_ch2", g_switch_ch2, 0); }
static int32_t tm_prop_switch_inching_rd_cb(void *data)    { return tm_data_set_string(data, "switch_inching", g_switch_inching, 0); }

/*===========================================================================*/
/* 写回调(平台下发属性设置)                                                   */
/*===========================================================================*/
static int32_t tm_prop_$OneNET_OneOS_VERSION_wr_cb(void *data)
{
    /* 版本号为系统保留属性，平台一般不下发；此处仅占位。 */
    (void)data;
    return 0;
}
static int32_t tm_prop_Switch_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    g_switch = val;
    LOG(LOG_LVL_INFO, "[tm] set Switch=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_child_lock_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    g_child_lock = val;
    LOG(LOG_LVL_INFO, "[tm] set child_lock=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_cycle_timer_wr_cb(void *data)
{
    char *val = NULL;
    tm_data_get_string(data, &val);
    if (val) {
        strncpy(g_cycle_timer, val, sizeof(g_cycle_timer) - 1);
        g_cycle_timer[sizeof(g_cycle_timer) - 1] = '\0';
        LOG(LOG_LVL_INFO, "[tm] set cycle_timer=%s\r\n", g_cycle_timer);
    }
    return 0;
}
static int32_t tm_prop_light_mode_wr_cb(void *data)
{
    int32_t val = 0;
    tm_data_get_enum(data, &val);
    g_light_mode = val;
    LOG(LOG_LVL_INFO, "[tm] set light_mode=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_overcharge_enable_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    g_overcharge_enable = val;
    LOG(LOG_LVL_INFO, "[tm] set overcharge_enable=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_random_timer_wr_cb(void *data)
{
    char *val = NULL;
    tm_data_get_string(data, &val);
    if (val) {
        strncpy(g_random_timer, val, sizeof(g_random_timer) - 1);
        g_random_timer[sizeof(g_random_timer) - 1] = '\0';
        LOG(LOG_LVL_INFO, "[tm] set random_timer=%s\r\n", g_random_timer);
    }
    return 0;
}
static int32_t tm_prop_relay_status_wr_cb(void *data)
{
    int32_t val = 0;
    tm_data_get_enum(data, &val);
    g_relay_status = val;
    LOG(LOG_LVL_INFO, "[tm] set relay_status=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_remote_enable_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    g_remote_enable = val;
    LOG(LOG_LVL_INFO, "[tm] set remote_enable=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_switch_ch1_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    g_switch_ch1 = val;
    LOG(LOG_LVL_INFO, "[tm] set switch_ch1=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_switch_ch2_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    g_switch_ch2 = val;
    LOG(LOG_LVL_INFO, "[tm] set switch_ch2=%d\r\n", (int)val);
    return 0;
}
static int32_t tm_prop_switch_inching_wr_cb(void *data)
{
    char *val = NULL;
    tm_data_get_string(data, &val);
    if (val) {
        strncpy(g_switch_inching, val, sizeof(g_switch_inching) - 1);
        g_switch_inching[sizeof(g_switch_inching) - 1] = '\0';
        LOG(LOG_LVL_INFO, "[tm] set switch_inching=%s\r\n", g_switch_inching);
    }
    return 0;
}

/*===========================================================================*/
/* 主动上报(notify)                                                           */
/*===========================================================================*/
int32_t tm_prop_$OneNET_OneOS_VERSION_notify(void *data, struct prop_$OneNET_OneOS_VERSION_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    void *structure = tm_data_struct_create();
    int32_t ret = 0;
    tm_data_struct_set_string(structure, "OneNET_OneOS_VERSION",
                              val.OneNET_OneOS_VERSION ? val.OneNET_OneOS_VERSION : g_oneos_ver);
    tm_data_set_struct(resource, "$OneNET_OneOS_VERSION", structure, ts);
    if (data == NULL) {
        ret = tm_post_property(resource, to);
    }
    return ret;
}
int32_t tm_prop_Current_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, "Current", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_Power_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, "Power", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_PowerConsumption_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, "PowerConsumption", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_Switch_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, "Switch", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_Voltage_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, "Voltage", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_child_lock_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, "child_lock", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_cycle_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, "cycle_timer", val ? val : g_cycle_timer, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_fault_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, "fault", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_light_mode_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, "light_mode", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_overcharge_enable_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, "overcharge_enable", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_random_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, "random_timer", val ? val : g_random_timer, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_relay_status_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, "relay_status", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_remote_enable_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, "remote_enable", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_switch_ch1_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, "switch_ch1", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_switch_ch2_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, "switch_ch2", val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_switch_inching_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, "switch_inching", val ? val : g_switch_inching, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}

/*===========================================================================*/
/* 属性/服务表                                                                */
/*===========================================================================*/
struct tm_prop_tbl_t tm_prop_list[] = {
    TM_PROPERTY_RW($OneNET_OneOS_VERSION),
    TM_PROPERTY_RO(Current),
    TM_PROPERTY_RO(Power),
    TM_PROPERTY_RO(PowerConsumption),
    TM_PROPERTY_RW(Switch),
    TM_PROPERTY_RO(Voltage),
    TM_PROPERTY_RW(child_lock),
    TM_PROPERTY_RW(cycle_timer),
    TM_PROPERTY_RO(fault),
    TM_PROPERTY_RW(light_mode),
    TM_PROPERTY_RW(overcharge_enable),
    TM_PROPERTY_RW(random_timer),
    TM_PROPERTY_RW(relay_status),
    TM_PROPERTY_RW(remote_enable),
    TM_PROPERTY_RW(switch_ch1),
    TM_PROPERTY_RW(switch_ch2),
    TM_PROPERTY_RW(switch_inching),
};
uint16_t tm_prop_list_size = ONENET_ARRAY_SIZE(tm_prop_list);

struct tm_svc_tbl_t tm_svc_list[] = {{0}};
uint16_t tm_svc_list_size = 0;

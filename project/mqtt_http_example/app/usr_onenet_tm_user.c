/**
 * @file usr_onenet_tm_user.c
 * @brief OneNET 物模型属性回调：薄适配层，读写均委托 socket_dev(单一真相源)。
 *
 * - 写回调：云端 property/set → socket_dev_set_*(SRC_MQTT) → 应用+持久化+通知BLE。
 * - 读回调：property/get → 返回 socket_dev_get_*。
 * - *_notify：供 socket_dev 主动上报 MQTT(OneJSON)，本文件保留实现。
 * 复杂定时(cycle/random/inching)的 MQTT string 取 BLE payload 的 hex(方案A)。
 */

#include "usr_onenet_tm_user.h"
#include "onenet.h"
#include "socket_dev.h"
#include "socket_proto.h"
#include "protocol_gen.h"

#include "utils/debug/log.h"
#include <string.h>

/* OneOS 版本(系统保留属性，上报固件版本字符串)。 */
static const char *g_oneos_ver = "ln882h_onenet_socket_v1";

/* hex 文本 → 二进制，返回写入字节数；非法/超长返回 0。 */
static uint8_t hex2bin(const char *hex, uint8_t *bin, uint8_t bin_max)
{
    uint8_t n = 0;
    if (hex == NULL) {
        return 0;
    }
    while (hex[0] && hex[1] && (n < bin_max)) {
        uint8_t hi = (uint8_t)hex[0];
        uint8_t lo = (uint8_t)hex[1];
        uint8_t b;
        if (hi >= '0' && hi <= '9') { b = (uint8_t)(hi - '0'); }
        else if (hi >= 'a' && hi <= 'f') { b = (uint8_t)(hi - 'a' + 10); }
        else if (hi >= 'A' && hi <= 'F') { b = (uint8_t)(hi - 'A' + 10); }
        else { return 0; }
        b = (uint8_t)(b << 4);
        if (lo >= '0' && lo <= '9') { b |= (uint8_t)(lo - '0'); }
        else if (lo >= 'a' && lo <= 'f') { b |= (uint8_t)(lo - 'a' + 10); }
        else if (lo >= 'A' && lo <= 'F') { b |= (uint8_t)(lo - 'A' + 10); }
        else { return 0; }
        bin[n++] = b;
        hex += 2;
    }
    return n;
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
static int32_t tm_prop_Current_rd_cb(void *data)           { return tm_data_set_float(data, "Current", socket_dev_get_current(), 0); }
static int32_t tm_prop_Power_rd_cb(void *data)             { return tm_data_set_float(data, "Power", socket_dev_get_power(), 0); }
static int32_t tm_prop_PowerConsumption_rd_cb(void *data)  { return tm_data_set_float(data, "PowerConsumption", socket_dev_get_energy(), 0); }
static int32_t tm_prop_Switch_rd_cb(void *data)            { return tm_data_set_bool(data, "Switch", socket_dev_get_switch(), 0); }
static int32_t tm_prop_Voltage_rd_cb(void *data)           { return tm_data_set_float(data, "Voltage", socket_dev_get_voltage(), 0); }
static int32_t tm_prop_child_lock_rd_cb(void *data)        { return tm_data_set_bool(data, "child_lock", socket_dev_get_child_lock(), 0); }
static int32_t tm_prop_cycle_timer_rd_cb(void *data)       { return tm_data_set_string(data, "cycle_timer", socket_proto_cycle_to_hex(), 0); }
static int32_t tm_prop_fault_rd_cb(void *data)             { return tm_data_set_enum(data, "fault", socket_dev_get_fault(), 0); }
static int32_t tm_prop_light_mode_rd_cb(void *data)        { return tm_data_set_enum(data, "light_mode", socket_dev_get_light_mode(), 0); }
static int32_t tm_prop_overcharge_enable_rd_cb(void *data) { return tm_data_set_bool(data, "overcharge_enable", socket_dev_get_overcharge(), 0); }
static int32_t tm_prop_random_timer_rd_cb(void *data)      { return tm_data_set_string(data, "random_timer", socket_proto_random_to_hex(), 0); }
static int32_t tm_prop_relay_status_rd_cb(void *data)      { return tm_data_set_enum(data, "relay_status", socket_dev_get_relay_status(), 0); }
static int32_t tm_prop_remote_enable_rd_cb(void *data)     { return tm_data_set_bool(data, "remote_enable", socket_dev_get_remote(), 0); }
static int32_t tm_prop_switch_ch1_rd_cb(void *data)        { return tm_data_set_bool(data, "switch_ch1", socket_dev_get_channel(1), 0); }
static int32_t tm_prop_switch_ch2_rd_cb(void *data)        { return tm_data_set_bool(data, "switch_ch2", socket_dev_get_channel(2), 0); }
static int32_t tm_prop_switch_inching_rd_cb(void *data)    { return tm_data_set_string(data, "switch_inching", socket_proto_inching_to_hex(), 0); }

/*===========================================================================*/
/* 写回调(云端 property/set)                                                  */
/*===========================================================================*/
static int32_t tm_prop_$OneNET_OneOS_VERSION_wr_cb(void *data) { (void)data; return 0; }

static int32_t tm_prop_Switch_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_dev_set_switch(val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_child_lock_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_dev_set_child_lock(val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_cycle_timer_wr_cb(void *data)
{
    char *hex = NULL;
    tm_data_get_string(data, &hex);
    if (hex) {
        uint8_t buf[10];
        set_cycle_timer_t c;
        uint8_t n = hex2bin(hex, buf, sizeof(buf));
        if ((n > 0) && (set_cycle_timer_unpack(buf, n, &c) == 0)) {
            socket_dev_set_cycle_timer(&c, SOCK_SRC_MQTT);
        }
    }
    return 0;
}
static int32_t tm_prop_light_mode_wr_cb(void *data)
{
    int32_t val = 0;
    tm_data_get_enum(data, &val);
    socket_dev_set_light_mode((uint8_t)val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_overcharge_enable_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_dev_set_overcharge(val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_random_timer_wr_cb(void *data)
{
    char *hex = NULL;
    tm_data_get_string(data, &hex);
    if (hex) {
        uint8_t buf[6];
        set_random_timer_t r;
        uint8_t n = hex2bin(hex, buf, sizeof(buf));
        if ((n > 0) && (set_random_timer_unpack(buf, n, &r) == 0)) {
            socket_dev_set_random_timer(&r, SOCK_SRC_MQTT);
        }
    }
    return 0;
}
static int32_t tm_prop_relay_status_wr_cb(void *data)
{
    int32_t val = 0;
    tm_data_get_enum(data, &val);
    socket_dev_set_relay_status((uint8_t)val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_remote_enable_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_dev_set_remote(val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_switch_ch1_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_dev_set_channel(1, val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_switch_ch2_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_dev_set_channel(2, val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_switch_inching_wr_cb(void *data)
{
    char *hex = NULL;
    tm_data_get_string(data, &hex);
    if (hex) {
        uint8_t buf[3];
        set_inching_sw_t i;
        uint8_t n = hex2bin(hex, buf, sizeof(buf));
        if ((n > 0) && (set_inching_sw_unpack(buf, n, &i) == 0)) {
            socket_dev_set_inching(&i, SOCK_SRC_MQTT);
        }
    }
    return 0;
}

/*===========================================================================*/
/* 主动上报(notify)：供 socket_dev 上报 MQTT                                  */
/*===========================================================================*/
int32_t tm_prop_$OneNET_OneOS_VERSION_notify(void *data, struct prop_$OneNET_OneOS_VERSION_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    void *structure = tm_data_struct_create();
    int32_t ret = 0;
    tm_data_struct_set_string(structure, "OneNET_OneOS_VERSION",
                              val.OneNET_OneOS_VERSION ? val.OneNET_OneOS_VERSION : g_oneos_ver);
    tm_data_set_struct(resource, "$OneNET_OneOS_VERSION", structure, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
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
    tm_data_set_string(resource, "cycle_timer", val ? val : socket_proto_cycle_to_hex(), ts);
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
    tm_data_set_string(resource, "random_timer", val ? val : socket_proto_random_to_hex(), ts);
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
    tm_data_set_string(resource, "switch_inching", val ? val : socket_proto_inching_to_hex(), ts);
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

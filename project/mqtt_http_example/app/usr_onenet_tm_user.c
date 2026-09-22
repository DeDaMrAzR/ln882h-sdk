/**
 * @file usr_onenet_tm_user.c
 * @brief OneNET 物模型属性回调：薄适配层，读写均委托 socket_dev(单一真相源)。
 *
 * 物模型 = model-18UjOqwFl6.json：
 *   Alarm(enum rw 0=过流 1=过压 2=欠压 3=过载)、Current/Power/PowerConsumption/
 *   Voltage(float r)、MAC/SN/Verison(string r)、overcharge(bool rw)、
 *   switch_N(bool rw, N=1..SOCK_CH_MAX)、timer(string rw, base64 标准定时)。
 * - 写回调：云端 property/set → socket_dev_set_*(SRC_MQTT) → 应用+持久化+通知BLE。
 * - 读回调：property/get → 返回 socket_dev_get_*。
 * - *_notify：供 socket_dev 主动上报 MQTT(OneJSON)。
 * 旧物模型属性(Switch/cycle_timer/...)由 SOCK_TM_LEGACY_EN 控制(默认 0)。
 */

#include "usr_onenet_tm_user.h"
#include "socket_app_config.h"
#include "onenet.h"
#include "socket_channel.h"
#include "socket_meter.h"
#include "socket_timer.h"
#include "socket_proto.h"
#include "usr_app.h"          /* usr_app_wifi_mac_get */
#include "protocol_gen.h"

#include "utils/debug/log.h"
#include "mbedtls/base64.h"

#include <string.h>

/*===========================================================================*/
/* 通道开关属性(按 SOCK_CH_MAX 编译期展开,1..8)                                */
/* OneNet 物模型：每通道一个 bool 属性 switch_N(SOCK_PROP_SWITCH_CH)。         */
/* 借鉴涂鸦 #if ELEC_CHANNEL_NUM>=N 阶梯展开套路，一份模板出全部通道。         */
/*===========================================================================*/
#define DEFINE_SWITCH_CH(n)                                                       \
static int32_t tm_prop_switch_##n##_rd_cb(void *data) {                         \
    return tm_data_set_bool(data, "switch_"#n, socket_channel_get_channel(n), 0);   \
}                                                                                 \
static int32_t tm_prop_switch_##n##_wr_cb(void *data) {                         \
    boolean v = 0; tm_data_get_bool(data, &v);                                    \
    socket_channel_set_channel(n, v, SOCK_SRC_MQTT);                                  \
    return 0;                                                                     \
}                                                                                 \
static int32_t tm_prop_switch_##n##_notify(void *data, boolean val, uint64_t ts, uint32_t to) { \
    void *r = (data != NULL) ? data : tm_data_create();                           \
    tm_data_set_bool(r, "switch_"#n, val, ts);                                  \
    return (data != NULL) ? 0 : tm_post_property(r, to);                          \
}

#if SOCK_CH_MAX >= 1
DEFINE_SWITCH_CH(1)
#endif
#if SOCK_CH_MAX >= 2
DEFINE_SWITCH_CH(2)
#endif
#if SOCK_CH_MAX >= 3
DEFINE_SWITCH_CH(3)
#endif
#if SOCK_CH_MAX >= 4
DEFINE_SWITCH_CH(4)
#endif
#if SOCK_CH_MAX >= 5
DEFINE_SWITCH_CH(5)
#endif
#if SOCK_CH_MAX >= 6
DEFINE_SWITCH_CH(6)
#endif
#if SOCK_CH_MAX >= 7
DEFINE_SWITCH_CH(7)
#endif
#if SOCK_CH_MAX >= 8
DEFINE_SWITCH_CH(8)
#endif

/* 通道主动上报分发：socket_dev 按通道号调用，转派到对应通道的 notify。 */
#define CH_NOTIFY_CASE(n) case n: tm_prop_switch_##n##_notify(NULL, (boolean)(on ? 1 : 0), 0, 3000); break;
void tm_prop_switch_ch_notify(uint8_t ch, bool on)
{
    switch (ch) {
#if SOCK_CH_MAX >= 1
    CH_NOTIFY_CASE(1)
#endif
#if SOCK_CH_MAX >= 2
    CH_NOTIFY_CASE(2)
#endif
#if SOCK_CH_MAX >= 3
    CH_NOTIFY_CASE(3)
#endif
#if SOCK_CH_MAX >= 4
    CH_NOTIFY_CASE(4)
#endif
#if SOCK_CH_MAX >= 5
    CH_NOTIFY_CASE(5)
#endif
#if SOCK_CH_MAX >= 6
    CH_NOTIFY_CASE(6)
#endif
#if SOCK_CH_MAX >= 7
    CH_NOTIFY_CASE(7)
#endif
#if SOCK_CH_MAX >= 8
    CH_NOTIFY_CASE(8)
#endif
    default: break;
    }
}
#undef CH_NOTIFY_CASE

/*===========================================================================*/
/* 内部：hex 编码(MAC 属性用，12 位大写无分隔符)                                */
/*===========================================================================*/
static void mac_to_hex(uint8_t mac[6], char out[13])
{
    static const char hexdigit[] = "0123456789ABCDEF";
    uint8_t i;
    for (i = 0u; i < 6u; i++) {
        out[i * 2u]     = hexdigit[(mac[i] >> 4) & 0x0Fu];
        out[i * 2u + 1u] = hexdigit[mac[i] & 0x0Fu];
    }
    out[12] = '\0';
}

/*===========================================================================*/
/* MQTT 上线后主动上报一次设备信息(MAC/SN/Verison，单包合并)。由 usr_app 在
 * 连接/重连成功沿调用。                                                       */
/*===========================================================================*/
void tm_post_device_info(void)
{
    void *res = tm_data_create();
    if (res == NULL) {
        return;
    }
    {
        uint8_t mac[6];
        char str[13];
        usr_app_wifi_mac_get(mac);
        mac_to_hex(mac, str);
        tm_data_set_string(res, SOCK_PROP_MAC, str, 0);
    }
    tm_data_set_string(res, SOCK_PROP_SN, SOCK_PROP_SN_VALUE, 0);
    tm_data_set_string(res, SOCK_PROP_VERSION, SOCK_FW_VERSION, 0);
    tm_post_property(res, 3000);   /* res 在内部释放 */
    LOG(LOG_LVL_INFO, "[tm] post device info: mac/sn/ver\r\n");
}

/*===========================================================================*/
/* 内部：float → 两位小数量化后的 double(平台 step=0.01 校验，见 socket_meter.c
 * meter_q2 注释；量化必须在 double 域做，float 展开长尾会被平台拒绝)。        */
/*===========================================================================*/
static double q2(double x)
{
    return (double)(int32_t)(x * 100.0 + 0.5) / 100.0;
}

/*===========================================================================*/
/* 读回调                                                                     */
/*===========================================================================*/
static int32_t tm_prop_Alarm_rd_cb(void *data)             { return tm_data_set_enum(data, SOCK_PROP_ALARM, socket_meter_get_fault(), 0); }
static int32_t tm_prop_Current_rd_cb(void *data)           { return tm_data_set_double(data, SOCK_PROP_CURRENT, q2(socket_meter_get_current()), 0); }
static int32_t tm_prop_MAC_rd_cb(void *data)
{
    uint8_t mac[6];
    char str[13];
    usr_app_wifi_mac_get(mac);
    mac_to_hex(mac, str);
    return tm_data_set_string(data, SOCK_PROP_MAC, str, 0);
}
static int32_t tm_prop_Power_rd_cb(void *data)             { return tm_data_set_double(data, SOCK_PROP_POWER, q2(socket_meter_get_power()), 0); }
static int32_t tm_prop_PowerConsumption_rd_cb(void *data)  { return tm_data_set_double(data, SOCK_PROP_ENERGY, q2(socket_meter_get_energy()), 0); }
static int32_t tm_prop_SN_rd_cb(void *data)                { return tm_data_set_string(data, SOCK_PROP_SN, SOCK_PROP_SN_VALUE, 0); }  /* 产测烧录前为空 */
static int32_t tm_prop_Verison_rd_cb(void *data)           { return tm_data_set_string(data, SOCK_PROP_VERSION, SOCK_FW_VERSION, 0); }
static int32_t tm_prop_overcharge_rd_cb(void *data)        { return tm_data_set_bool(data, SOCK_PROP_OVERCHARGE, socket_meter_get_overcharge(), 0); }
#if SOCK_TIMER_STANDARD_EN
static int32_t tm_prop_timer_rd_cb(void *data)             { return tm_data_set_string(data, SOCK_PROP_TIMER, socket_timer_task_b64(), 0); }
#endif
static int32_t tm_prop_Voltage_rd_cb(void *data)           { return tm_data_set_double(data, SOCK_PROP_VOLTAGE, q2(socket_meter_get_voltage()), 0); }
/* switch_N 的读回调由 DEFINE_SWITCH_CH(n) 按 SOCK_CH_MAX 展开 */

/*===========================================================================*/
/* 写回调(云端 property/set)                                                  */
/*===========================================================================*/
static int32_t tm_prop_Alarm_wr_cb(void *data) { (void)data; return 0; }   /* 告警为设备侧只读语义，云端下发仅应答 */
static int32_t tm_prop_overcharge_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_meter_set_overcharge(val, SOCK_SRC_MQTT);
    return 0;
}
#if SOCK_TIMER_STANDARD_EN
static int32_t tm_prop_timer_wr_cb(void *data)
{
    char *val = NULL;
    tm_data_get_string(data, &val);
    if (val != NULL) {
        if (val[0] == '\0') {
            socket_timer_task_clear(SOCK_SRC_MQTT);        /* ""=删除全部定时点 */
        } else {
            uint8_t raw[SOCK_TIMER_TASK_MAX * 9u];
            size_t olen = 0u;
            if (mbedtls_base64_decode(raw, sizeof(raw), &olen,
                                      (const uint8_t *)val, strlen(val)) == 0) {
                socket_timer_task_set(raw, (uint16_t)olen, SOCK_SRC_MQTT);
            } else {
                LOG(LOG_LVL_WARN, "[tm] timer b64 decode fail\r\n");
            }
        }
    }
    return 0;
}
#endif
/* switch_N 的写回调由 DEFINE_SWITCH_CH(n) 按 SOCK_CH_MAX 展开 */

/*===========================================================================*/
/* 主动上报(notify)：供 socket_dev 上报 MQTT                                  */
/*===========================================================================*/
int32_t tm_prop_Alarm_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, SOCK_PROP_ALARM, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_Current_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, SOCK_PROP_CURRENT, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_MAC_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    if ((val == NULL) || (val[0] == '\0')) {
        uint8_t mac[6];
        char str[13];
        usr_app_wifi_mac_get(mac);
        mac_to_hex(mac, str);
        val = str;
    }
    tm_data_set_string(resource, SOCK_PROP_MAC, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_Power_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, SOCK_PROP_POWER, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_PowerConsumption_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, SOCK_PROP_ENERGY, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_SN_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, SOCK_PROP_SN, val ? val : "", ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_Verison_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, SOCK_PROP_VERSION, val ? val : SOCK_FW_VERSION, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_overcharge_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, SOCK_PROP_OVERCHARGE, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
#if SOCK_TIMER_STANDARD_EN
int32_t tm_prop_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, SOCK_PROP_TIMER, val ? val : socket_timer_task_b64(), ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
#endif
int32_t tm_prop_Voltage_notify(void *data, float32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_float(resource, SOCK_PROP_VOLTAGE, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}

/*===========================================================================*/
/* 旧物模型属性(SOCK_TM_LEGACY_EN=1 时编译)                                    */
/*===========================================================================*/
#if SOCK_TM_LEGACY_EN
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

static const char *g_oneos_ver = SOCK_FW_VERSION;

static int32_t tm_prop_$OneNET_OneOS_VERSION_rd_cb(void *data)
{
    void *structure = tm_data_struct_create();
    tm_data_struct_set_string(structure, "OneNET_OneOS_VERSION", g_oneos_ver);
    tm_data_struct_set_data(data, "$OneNET_OneOS_VERSION", structure);
    return 0;
}
static int32_t tm_prop_Switch_rd_cb(void *data)            { return tm_data_set_bool(data, SOCK_PROP_SWITCH, socket_channel_get_switch(), 0); }
static int32_t tm_prop_child_lock_rd_cb(void *data)        { return tm_data_set_bool(data, SOCK_PROP_CHILD_LOCK, socket_channel_get_child_lock(), 0); }
static int32_t tm_prop_light_mode_rd_cb(void *data)        { return tm_data_set_enum(data, SOCK_PROP_LIGHT_MODE, socket_channel_get_light_mode(), 0); }
static int32_t tm_prop_relay_status_rd_cb(void *data)      { return tm_data_set_enum(data, SOCK_PROP_RELAY_STATUS, socket_channel_get_relay_status(), 0); }
static int32_t tm_prop_remote_enable_rd_cb(void *data)     { return tm_data_set_bool(data, SOCK_PROP_REMOTE, socket_channel_get_remote(), 0); }
#if SOCK_FAULT_EN
static int32_t tm_prop_fault_rd_cb(void *data)             { return tm_data_set_enum(data, SOCK_PROP_FAULT, socket_meter_get_fault(), 0); }
#endif
#if SOCK_TIMER_CYCLE_EN
static int32_t tm_prop_cycle_timer_rd_cb(void *data)       { return tm_data_set_string(data, SOCK_PROP_CYCLE_TIMER, socket_proto_cycle_to_hex(), 0); }
#endif
#if SOCK_TIMER_RANDOM_EN
static int32_t tm_prop_random_timer_rd_cb(void *data)      { return tm_data_set_string(data, SOCK_PROP_RANDOM_TIMER, socket_proto_random_to_hex(), 0); }
#endif
#if SOCK_TIMER_INCHING_EN
static int32_t tm_prop_switch_inching_rd_cb(void *data)    { return tm_data_set_string(data, SOCK_PROP_INCHING, socket_proto_inching_to_hex(), 0); }
#endif

static int32_t tm_prop_$OneNET_OneOS_VERSION_wr_cb(void *data) { (void)data; return 0; }
static int32_t tm_prop_Switch_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_channel_set_switch(val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_child_lock_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_channel_set_child_lock(val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_light_mode_wr_cb(void *data)
{
    int32_t val = 0;
    tm_data_get_enum(data, &val);
    socket_channel_set_light_mode((uint8_t)val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_relay_status_wr_cb(void *data)
{
    int32_t val = 0;
    tm_data_get_enum(data, &val);
    socket_channel_set_relay_status((uint8_t)val, SOCK_SRC_MQTT);
    return 0;
}
static int32_t tm_prop_remote_enable_wr_cb(void *data)
{
    boolean val = 0;
    tm_data_get_bool(data, &val);
    socket_channel_set_remote(val, SOCK_SRC_MQTT);
    return 0;
}
#if SOCK_TIMER_CYCLE_EN
static int32_t tm_prop_cycle_timer_wr_cb(void *data)
{
    char *hex = NULL;
    tm_data_get_string(data, &hex);
    if (hex) {
        uint8_t buf[10];
        set_cycle_timer_t c;
        uint8_t n = hex2bin(hex, buf, sizeof(buf));
        if ((n > 0) && (set_cycle_timer_unpack(buf, n, &c) == 0)) {
            socket_timer_set_cycle(&c, SOCK_SRC_MQTT);
        }
    }
    return 0;
}
#endif
#if SOCK_TIMER_RANDOM_EN
static int32_t tm_prop_random_timer_wr_cb(void *data)
{
    char *hex = NULL;
    tm_data_get_string(data, &hex);
    if (hex) {
        uint8_t buf[6];
        set_random_timer_t r;
        uint8_t n = hex2bin(hex, buf, sizeof(buf));
        if ((n > 0) && (set_random_timer_unpack(buf, n, &r) == 0)) {
            socket_timer_set_random(&r, SOCK_SRC_MQTT);
        }
    }
    return 0;
}
#endif
#if SOCK_TIMER_INCHING_EN
static int32_t tm_prop_switch_inching_wr_cb(void *data)
{
    char *hex = NULL;
    tm_data_get_string(data, &hex);
    if (hex) {
        uint8_t buf[3];
        set_inching_sw_t i;
        uint8_t n = hex2bin(hex, buf, sizeof(buf));
        if ((n > 0) && (set_inching_sw_unpack(buf, n, &i) == 0)) {
            socket_timer_set_inching(&i, SOCK_SRC_MQTT);
        }
    }
    return 0;
}
#endif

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
int32_t tm_prop_Switch_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, SOCK_PROP_SWITCH, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_child_lock_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, SOCK_PROP_CHILD_LOCK, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_fault_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, SOCK_PROP_FAULT, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_light_mode_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, SOCK_PROP_LIGHT_MODE, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_relay_status_notify(void *data, int32_t val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_enum(resource, SOCK_PROP_RELAY_STATUS, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
int32_t tm_prop_remote_enable_notify(void *data, boolean val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_bool(resource, SOCK_PROP_REMOTE, val, ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
#if SOCK_TIMER_CYCLE_EN
int32_t tm_prop_cycle_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, SOCK_PROP_CYCLE_TIMER, val ? val : socket_proto_cycle_to_hex(), ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
#endif
#if SOCK_TIMER_RANDOM_EN
int32_t tm_prop_random_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, SOCK_PROP_RANDOM_TIMER, val ? val : socket_proto_random_to_hex(), ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
#endif
#if SOCK_TIMER_INCHING_EN
int32_t tm_prop_switch_inching_notify(void *data, const char *val, uint64_t ts, uint32_t to)
{
    void *resource = (data != NULL) ? data : tm_data_create();
    int32_t ret = 0;
    tm_data_set_string(resource, SOCK_PROP_INCHING, val ? val : socket_proto_inching_to_hex(), ts);
    if (data == NULL) { ret = tm_post_property(resource, to); }
    return ret;
}
#endif
#endif /* SOCK_TM_LEGACY_EN */

/*===========================================================================*/
/* 属性/服务表                                                                */
/*===========================================================================*/
struct tm_prop_tbl_t tm_prop_list[] = {
    TM_PROPERTY_RW(Alarm),
    TM_PROPERTY_RO(Current),
    TM_PROPERTY_RO(MAC),
    TM_PROPERTY_RO(Power),
    TM_PROPERTY_RO(PowerConsumption),
    TM_PROPERTY_RO(SN),
    TM_PROPERTY_RO(Verison),
    TM_PROPERTY_RW(overcharge),
#if SOCK_TIMER_STANDARD_EN
    TM_PROPERTY_RW(timer),
#endif
    TM_PROPERTY_RO(Voltage),
    TM_PROPERTY_RW(switch_1),
#if SOCK_CH_MAX >= 2
    TM_PROPERTY_RW(switch_2),
#endif
#if SOCK_CH_MAX >= 3
    TM_PROPERTY_RW(switch_3),
#endif
#if SOCK_CH_MAX >= 4
    TM_PROPERTY_RW(switch_4),
#endif
#if SOCK_CH_MAX >= 5
    TM_PROPERTY_RW(switch_5),
#endif
#if SOCK_CH_MAX >= 6
    TM_PROPERTY_RW(switch_6),
#endif
#if SOCK_CH_MAX >= 7
    TM_PROPERTY_RW(switch_7),
#endif
#if SOCK_CH_MAX >= 8
    TM_PROPERTY_RW(switch_8),
#endif
/* ---- 旧物模型属性(SOCK_TM_LEGACY_EN=1 时恢复) ---- */
#if SOCK_TM_LEGACY_EN
    TM_PROPERTY_RW($OneNET_OneOS_VERSION),
    TM_PROPERTY_RW(Switch),
    TM_PROPERTY_RW(child_lock),
#if SOCK_TIMER_CYCLE_EN
    TM_PROPERTY_RW(cycle_timer),
#endif
#if SOCK_FAULT_EN
    TM_PROPERTY_RO(fault),
#endif
    TM_PROPERTY_RW(light_mode),
    TM_PROPERTY_RW(relay_status),
    TM_PROPERTY_RW(remote_enable),
#if SOCK_TIMER_RANDOM_EN
    TM_PROPERTY_RW(random_timer),
#endif
#if SOCK_TIMER_INCHING_EN
    TM_PROPERTY_RW(switch_inching),
#endif
#endif /* SOCK_TM_LEGACY_EN */
};
uint16_t tm_prop_list_size = ONENET_ARRAY_SIZE(tm_prop_list);

struct tm_svc_tbl_t tm_svc_list[] = {{0}};
uint16_t tm_svc_list_size = 0;

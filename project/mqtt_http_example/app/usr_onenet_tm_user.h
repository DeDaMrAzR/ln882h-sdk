/**
 * @file usr_onenet_tm_user.h
 * @brief 设备物模型属性点定义(对照 OneNET 平台生成的 tm_user.c 复刻全部属性点)。
 *
 * 属性清单(17 个)：
 *   $OneNET_OneOS_VERSION(struct/RW)、Current/Power/PowerConsumption/Voltage(float/RO)、
 *   Switch/child_lock/overcharge_enable/remote_enable/switch_ch1/switch_ch2(bool/RW)、
 *   fault/light_mode/relay_status(enum/RW[部分RO])、
 *   cycle_timer/random_timer/switch_inching(string/RW)。
 */
#ifndef __USR_ONENET_TM_USER_H__
#define __USR_ONENET_TM_USER_H__

#include "onenet.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 结构体属性：OneOS 版本(系统保留属性，这里上报固件版本字符串)。 */
struct prop_$OneNET_OneOS_VERSION_t {
    char *OneNET_OneOS_VERSION;
};

/* 属性/服务表(在 .c 中定义)。 */
extern struct tm_prop_tbl_t tm_prop_list[];
extern uint16_t             tm_prop_list_size;
extern struct tm_svc_tbl_t  tm_svc_list[];
extern uint16_t             tm_svc_list_size;

/**
 * @brief 由 usr_app 周期刷新测量量(供只读属性 Current/Power/PowerConsumption/Voltage 上报/读取)。
 */
void tm_user_set_measurements(float32_t voltage, float32_t current,
                              float32_t power, float32_t power_consumption);

/* 主动上报(notify)：data 为 NULL 时立即上报，非 NULL 时累加到该对象后由调用方统一上报。 */
int32_t tm_prop_$OneNET_OneOS_VERSION_notify(void *data, struct prop_$OneNET_OneOS_VERSION_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_Current_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_Power_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_PowerConsumption_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_Switch_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_Voltage_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_child_lock_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_cycle_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_fault_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_light_mode_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_overcharge_enable_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_random_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_relay_status_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_remote_enable_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_switch_ch1_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_switch_ch2_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_switch_inching_notify(void *data, const char *val, uint64_t ts, uint32_t to);

#ifdef __cplusplus
}
#endif

#endif /* __USR_ONENET_TM_USER_H__ */

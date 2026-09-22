/**
 * @file usr_onenet_tm_user.h
 * @brief 设备物模型属性点定义(对照 OneNET 物模型 model-18UjOqwFl6.json)。
 *
 * 属性清单(11 个)：
 *   Alarm(enum/RW 0=过流 1=过压 2=欠压 3=过载)、
 *   Current/Power/PowerConsumption/Voltage(float/RO)、
 *   MAC/SN/Verison(string/RO)、overcharge(bool/RW)、switch_1(bool/RW)、
 *   timer(string/RW, base64 N×9B 标准定时)。
 * 旧物模型属性(Switch/cycle_timer 等)由 SOCK_TM_LEGACY_EN 控制，默认裁剪。
 */
#ifndef __USR_ONENET_TM_USER_H__
#define __USR_ONENET_TM_USER_H__

#include "onenet.h"
#include "socket_app_config.h"   /* SOCK_TM_LEGACY_EN / SOCK_CH_MAX */
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 属性/服务表(在 .c 中定义)。 */
extern struct tm_prop_tbl_t tm_prop_list[];
extern uint16_t             tm_prop_list_size;
extern struct tm_svc_tbl_t  tm_svc_list[];
extern uint16_t             tm_svc_list_size;

/* 主动上报(notify)：data 为 NULL 时立即上报，非 NULL 时累加到该对象后由调用方统一上报。 */
int32_t tm_prop_Alarm_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_Current_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_MAC_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_Power_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_PowerConsumption_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_SN_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_Verison_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_overcharge_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_Voltage_notify(void *data, float32_t val, uint64_t ts, uint32_t to);
/* 通道开关主动上报分发(通道号 1..SOCK_CH_MAX)；具体 switch_N 由配置展开。 */
void tm_prop_switch_ch_notify(uint8_t ch, bool on);

/** MQTT 上线后主动上报一次设备信息(MAC/SN/Verison，单包)。由 usr_app 在连接沿调用。 */
void tm_post_device_info(void);

/* ---- 旧物模型(MQTT-model-H8EAwfJ2a8.json)属性，SOCK_TM_LEGACY_EN=1 时编译 ---- */
#if SOCK_TM_LEGACY_EN
struct prop_$OneNET_OneOS_VERSION_t {
    char *OneNET_OneOS_VERSION;
};
int32_t tm_prop_$OneNET_OneOS_VERSION_notify(void *data, struct prop_$OneNET_OneOS_VERSION_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_Switch_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_child_lock_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_cycle_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_fault_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_light_mode_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_random_timer_notify(void *data, const char *val, uint64_t ts, uint32_t to);
int32_t tm_prop_relay_status_notify(void *data, int32_t val, uint64_t ts, uint32_t to);
int32_t tm_prop_remote_enable_notify(void *data, boolean val, uint64_t ts, uint32_t to);
int32_t tm_prop_switch_inching_notify(void *data, const char *val, uint64_t ts, uint32_t to);
#endif /* SOCK_TM_LEGACY_EN */

#ifdef __cplusplus
}
#endif

#endif /* __USR_ONENET_TM_USER_H__ */

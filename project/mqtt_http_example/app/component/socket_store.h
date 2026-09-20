/**
 * @file socket_store.h
 * @brief 插座参数持久化(基于 SDK ln_kv)。
 *
 * ln_kv 已在 main.c 初始化；本模块只做薄封装：开关态/配置/定时参数/电量 断电保存。
 */
#ifndef __SOCKET_STORE_H__
#define __SOCKET_STORE_H__

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* KV 键名(短串，节省 flash)。 */
#define STORE_KEY_SWITCH   "sw_main"   /* 总开关 */
#define STORE_KEY_CH1      "sw_ch1"
#define STORE_KEY_CH2      "sw_ch2"
#define STORE_KEY_RSTATUS  "rstatus"   /* 上电状态 relay_status */
#define STORE_KEY_LMODE    "lmode"     /* 指示灯 light_mode */
#define STORE_KEY_CLOCK    "childlock" /* 童锁 */
#define STORE_KEY_OVRCHG   "ovrchg"    /* 过充保护 */
#define STORE_KEY_REMOTE   "remote"    /* 遥控器 */
/* 注：电量累计(PowerConsumption)不走 KV，见 socket_energy 模块(append 日志)。 */
#define STORE_KEY_CYCLE    "cycle"     /* 循环定时 */
#define STORE_KEY_RANDOM   "random"    /* 随机定时 */
#define STORE_KEY_INCHING  "inch"      /* 点动 */
#define STORE_KEY_TM_TASK  "tm_task"   /* 标准定时(DP44 格式 N×9B/点, timer_dp_protocol) */
#define STORE_KEY_METERCAL "mcal"      /* 计量产测校准系数(hal_meter_bl09x2.c) */
#define STORE_KEY_MFSTAT   "mfstat"    /* 成品产测结果(socket_factory.c) */
#define STORE_KEY_SSID      "wssid"    /* BLE 配网保存的 WiFi SSID(socket_net_cfg) */
#define STORE_KEY_WPWD      "wpwd"     /* BLE 配网保存的 WiFi 密码(socket_net_cfg) */

/** KV 空间已在 main.c 初始化，这里仅占位/可加自检。 */
void store_init(void);

/** 通道持久化键(ch 为 1 基,1..8)：返回 "sw_ch1".."sw_ch8"；越界返回 NULL。 */
const char *store_key_ch(uint8_t ch);

/** 存一个 u8。0=成功。 */
int store_set_u8(const char *key, uint8_t v);
/** 取一个 u8；不存在或失败时写入 def。返回 0=命中缓存，-1=用默认。 */
int store_get_u8(const char *key, uint8_t *v, uint8_t def);

/** 存任意 blob。0=成功。 */
int store_set_blob(const char *key, const void *data, size_t len);
/** 取 blob 到 buf；返回实际长度，0=不存在/失败。 */
int store_get_blob(const char *key, void *buf, size_t buf_size);

/** 删一个键(解绑/恢复出厂用)。0=成功/不存在。 */
int store_del(const char *key);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_STORE_H__ */

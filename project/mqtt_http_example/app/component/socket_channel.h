/**
 * @file socket_channel.h
 * @brief 通道/总控 + 本地 UI(按键/LED) + 通道相关配置属性。
 *
 * 对应涂鸦 application_components/app_elec_dev_control(app_elec_channel/button/led)。
 * 单一真相源：所有通断控制(BLE/MQTT/本地按键/定时)经此模块，应用→驱动HAL→持久化→
 * 向"非来源"通道通知。计量/定时模块通过 socket_channel_any_on / set_channel 协同。
 */
#ifndef __SOCKET_CHANNEL_H__
#define __SOCKET_CHANNEL_H__

#include <stdbool.h>
#include <stdint.h>
#include "socket_app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 控制来源：用于"回避来源通道"避免回环通知。 */
typedef enum {
    SOCK_SRC_NONE  = 0,
    SOCK_SRC_BLE   = 1,
    SOCK_SRC_MQTT  = 2,
    SOCK_SRC_LOCAL = 3,   /* 本地按键/定时/保护触发，需通知 BLE+MQTT 双通道 */
} sock_src_t;

/** 初始化：加载持久化、按上电状态恢复继电器、HAL 板级初始化。 */
void socket_channel_init(void);

/** 连接状态(影响指示灯)。 */
void socket_channel_set_ble_connected(bool on);
void socket_channel_set_mqtt_connected(bool on);

/* ---- 通道控制 ---- */
void socket_channel_set_switch(bool on, sock_src_t src);              /* 总开关：作用于全部通道 */
void socket_channel_set_channel(uint8_t ch, bool on, sock_src_t src); /* ch: 1..SOCK_CH_MAX */
bool  socket_channel_get_switch(void);
bool  socket_channel_get_channel(uint8_t ch);
bool  socket_channel_any_on(void);   /* 任意通道导通(供计量/定时判断带载) */

/* ---- 通道相关配置属性 ---- */
void    socket_channel_set_relay_status(uint8_t mode, sock_src_t src);   /* 0=记忆 1=开 2=关 */
void    socket_channel_set_light_mode(uint8_t mode, sock_src_t src);
void    socket_channel_set_child_lock(bool on, sock_src_t src);
void    socket_channel_set_remote(bool on, sock_src_t src);
uint8_t socket_channel_get_relay_status(void);
uint8_t socket_channel_get_light_mode(void);
uint8_t socket_channel_get_child_lock(void);
uint8_t socket_channel_get_remote(void);

/* ---- 周期：本地 UI(按键事件→功能 + 指示灯 + 错峰合闸补合)，约 50ms 调用 ---- */
void socket_channel_ui_tick(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_CHANNEL_H__ */

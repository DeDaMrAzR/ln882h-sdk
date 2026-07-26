/**
 * @file socket_dev.h
 * @brief 插座设备状态模型 + 业务逻辑(单一真相源)。
 *
 * BLE 指令与 MQTT 属性设置 都进入同一组 socket_dev_set_*()：
 *   应用状态 → 存KV → 驱动HAL → 向"非来源"通道通知(BLE Notify / MQTT post)。
 * 读侧 socket_dev_get_*() 同时供 BLE 查询帧与 MQTT property/get 回复。
 */
#ifndef __SOCKET_DEV_H__
#define __SOCKET_DEV_H__

#include <stdbool.h>
#include <stdint.h>

#include "protocol_gen.h"   /* set_*_t 定时结构体 */

#ifdef __cplusplus
extern "C" {
#endif

/** 控制来源：用于"回避来源通道"避免回环通知。 */
typedef enum {
    SOCK_SRC_NONE  = 0,
    SOCK_SRC_BLE   = 1,
    SOCK_SRC_MQTT  = 2,
    SOCK_SRC_LOCAL = 3,   /* 本地按键/定时触发，需通知 BLE+MQTT 双通道 */
} sock_src_t;

/** 初始化：加载持久化参数、按上电状态恢复继电器。在 WiFi/拿IP 之前调用。 */
void socket_dev_init(void);

/** 连接状态(影响指示灯/是否上报)。 */
void socket_dev_set_ble_connected(bool on);
void socket_dev_set_mqtt_connected(bool on);

/* ---- 控制类 setter（src=来源通道） ---- */
void socket_dev_set_switch(bool on, sock_src_t src);              /* 总开关：作用于全部通道 */
void socket_dev_set_channel(uint8_t ch, bool on, sock_src_t src); /* ch: 1 或 2 */
void socket_dev_set_countdown(const set_count_down_t *cd, sock_src_t src);
/** 读取倒计时剩余(out 填充 channel_enable/action/剩余 h:m:s)。返回 true=进行中。 */
bool socket_dev_get_countdown_remaining(set_count_down_t *out);
void socket_dev_set_cycle_timer(const set_cycle_timer_t *c, sock_src_t src);
void socket_dev_set_random_timer(const set_random_timer_t *r, sock_src_t src);
void socket_dev_set_inching(const set_inching_sw_t *i, sock_src_t src);
void socket_dev_set_relay_status(uint8_t mode, sock_src_t src);   /* 0=记忆/1=开/2=关 */
void socket_dev_set_light_mode(uint8_t mode, sock_src_t src);
void socket_dev_set_child_lock(bool on, sock_src_t src);
void socket_dev_set_overcharge(bool on, sock_src_t src);
void socket_dev_set_remote(bool on, sock_src_t src);

/* ---- 读侧 getter ---- */
bool    socket_dev_get_switch(void);
bool    socket_dev_get_channel(uint8_t ch);
float   socket_dev_get_voltage(void);
float   socket_dev_get_current(void);
float   socket_dev_get_power(void);
float   socket_dev_get_energy(void);
uint8_t socket_dev_get_relay_status(void);
uint8_t socket_dev_get_light_mode(void);
uint8_t socket_dev_get_child_lock(void);
uint8_t socket_dev_get_overcharge(void);
uint8_t socket_dev_get_remote(void);
uint8_t socket_dev_get_fault(void);
void    socket_dev_get_cycle_timer(set_cycle_timer_t *out);
void    socket_dev_get_random_timer(set_random_timer_t *out);
void    socket_dev_get_inching(set_inching_sw_t *out);

/* ---- 周期处理(usr_app 每秒调用) ---- */
void socket_dev_meter_tick(uint32_t now_ms);  /* 采计量 + 累计电量 + 周期上报 + 存KV */
void socket_dev_timer_tick(uint32_t now_ms);  /* 倒计时/循环/随机 定时引擎 */
void socket_dev_ui_tick(uint32_t now_ms);     /* 按键事件分发 + 指示灯驱动(约 50ms 调用) */

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_DEV_H__ */

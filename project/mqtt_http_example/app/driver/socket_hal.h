/**
 * @file socket_hal.h
 * @brief 智能插座硬件抽象层(HAL)。
 *
 * 当前为桩实现：继电器/LED/按键/计量仅打印或返回模拟值。
 * 真实硬件(BL0942/BL0937 计量IC UART、继电器/LED/按键 GPIO、过零检测)替换桩即可，
 * 上层(socket_dev/protocol)无需改动。
 */
#ifndef __SOCKET_HAL_H__
#define __SOCKET_HAL_H__

#include <stdbool.h>
#include <stdint.h>

#include "socket_app_config.h"   /* SOCK_CH_MAX 等产品配置 */

#ifdef __cplusplus
extern "C" {
#endif

/* 通道数由配置驱动(1..8)。Switch=总控(作用于全部通道)。 */
#define HAL_RELAY_CH_MAX   (SOCK_CH_MAX)

/** 初始化全部硬件(继电器/LED/按键/计量)。 */
void hal_board_init(void);

/* ---- 继电器 ---- */
void hal_relay_set(uint8_t ch, bool on);   /* ch: 0..HAL_RELAY_CH_MAX-1 */
bool hal_relay_get(uint8_t ch);

/* ---- 指示灯 ---- */
void hal_led_set_net(bool online);         /* 联网状态变化时调用(配网/在线/离线) */
/** 周期驱动指示灯：依据 联网状态 + 继电器 + light_mode 计算输出。约 50ms 调用一次。 */
void hal_led_tick(uint32_t now_ms, bool any_relay_on, uint8_t light_mode);

/* ---- 按键 ---- */
void hal_key_init(void);
/** 原始按键按下状态(true=按下)。TODO: 接真实 GPIO 输入(消抖前电平)。 */
bool hal_key_raw_pressed(void);
typedef enum {
    HAL_KEY_EVT_NONE = 0,
    HAL_KEY_EVT_SHORT_PRESS,    /* 短按：总开/关 */
    HAL_KEY_EVT_LONG_PRESS,     /* 长按(>2s)：重置配网 */
    HAL_KEY_EVT_MULTI_PRESS,    /* 多击(≥3次)：童锁解锁 */
} hal_key_evt_t;
/** 按键状态机(去抖+短/长/多击识别)，约 50ms 调用一次。 */
hal_key_evt_t hal_key_poll(uint32_t now_ms);

/* ---- 计量(模拟值) ---- */
/**
 * @brief 读取瞬时电压/电流/功率。
 *        桩：电压≈220V；继电器开时电流随时间小幅变化、功率=U*I；关时电流/功率≈0。
 */
void hal_meter_read(float *voltage, float *current, float *power);

/* ---- 系统 ---- */
/** 重置配网：清除已存 WiFi STA 凭据并软重启(长按触发)。不返回。 */
void hal_system_reset_pairing(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_HAL_H__ */

/**
 * @file socket_hal.h
 * @brief 智能插座硬件抽象层(HAL)。
 *
 * 继电器/LED/按键已接 LN882H GPIO(管脚映射表见 socket_hal.c，编号=涂鸦 IO 号)；
 * 计量按 SOCK_METER_CHIP 选编 hal_meter_*.c(BL0942 UART / BL0937 脉冲为骨架)。
 * 上层(socket_dev/protocol)无需改动。
 */
#ifndef __SOCKET_HAL_H__
#define __SOCKET_HAL_H__

#include <stdbool.h>
#include <stdint.h>

#include "socket_app_config.h"   /* SOCK_CH_MAX 等产品配置 */
#include "hal/hal_gpio.h"        /* sock_io_lookup 的 gpio_pin_t */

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

/* ---- 管脚换算(供 hal_meter_*.c 复用) ---- */
/** 涂鸦/GPIO 顺序编号 → GPIOA/GPIOB 物理口。0..15=PA0..PA15,16..31=PB0..PB15。
 *  返回 false=编号无效(0xFF/越界)。 */
bool sock_io_lookup(uint8_t io, uint32_t *base, gpio_pin_t *pin);

/* ---- 指示灯 ---- */
void hal_led_set_net(bool online);         /* 联网状态变化时调用(配网/在线/离线) */
/** 周期驱动指示灯：依据 联网状态 + 继电器 + light_mode 计算输出。约 50ms 调用一次。 */
void hal_led_tick(uint32_t now_ms, bool any_relay_on, uint8_t light_mode);
/** 直接强控 LED(产测等特殊灯效)，绕过 hal_led_tick 的正常计算。 */
void hal_led_force(bool on);

/* ---- 按键 ---- */
void hal_key_init(void);
/** 原始按键按下状态(true=按下，已按 SOCK_KEY0_DEBOUNCE_MS 去抖)。 */
bool hal_key_raw_pressed(void);
typedef enum {
    HAL_KEY_EVT_NONE = 0,
    HAL_KEY_EVT_SHORT_PRESS,    /* 短按：总开/关 */
    HAL_KEY_EVT_LONG_PRESS,     /* 长按(>2s)：重置配网 */
    HAL_KEY_EVT_MULTI_PRESS,    /* 多击(≥3次)：童锁解锁 */
} hal_key_evt_t;
/** 按键状态机(去抖+短/长/多击识别)，约 50ms 调用一次。 */
hal_key_evt_t hal_key_poll(uint32_t now_ms);

/* ---- 计量 ---- */
/** 计量芯片初始化(GPIO/定时器/UART + 加载 KV 校准系数)。在 socket_meter_init 前调用一次。 */
void hal_meter_init(void);

/**
 * @brief 读取瞬时电压/电流/功率(最新采样缓存，非阻塞)。
 *        选中芯片由 SOCK_METER_CHIP 决定(stub/bl0942/bl0937)。
 */
void hal_meter_read(float *voltage, float *current, float *power);

/**
 * @brief 产测校准：在标准负载下采样并持久化计量系数到 KV。
 *        阻塞数秒(采样窗口)；上电后驱动自动加载 KV，未命中则用芯片默认系数。
 * @param v_x10 标准电压，0.1V 单位(220.0V → 2200)
 * @param i_ma  标准电流，mA 单位(0.392A → 392)
 * @param p_x10 标准功率，0.1W 单位(86.4W → 864)
 * @retval 0 成功(系数已写入 KV)  -1 失败(采样无效/不支持)
 * @note  需接标准负载(如 560Ω/220V/1mΩ 校准台)后调用；stub 芯片恒返回 -1。
 */
int hal_meter_calibrate(uint32_t v_x10, uint32_t i_ma, uint32_t p_x10);

/**
 * @brief 读取本次上电累计电量(Wh)。仅 BL0937 实现(CF 脉冲计数折算，
 *        对照涂鸦 TDD_ELE_BL0937_E_REF)；其他芯片无此实现，socket_meter
 *        仅在 BL0937 下调用，否则退回 energy_acc_power 功率积分。
 */
uint32_t hal_meter_energy_wh(void);

/* ---- 系统 ---- */
/** 重置配网：清除已存 WiFi STA 凭据并软重启(长按触发)。不返回。 */
void hal_system_reset_pairing(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_HAL_H__ */

/**
 * @file socket_timer.h
 * @brief 定时引擎：标准定时 / 倒计时 / 循环 / 随机 / 点动。
 *
 * 标准定时(默认使能)：《timer_dp_protocol_v1.0.1.md》DP44 格式 —— 物模型 timer
 * 属性(string)承载 base64(N×9B)，全量覆盖下发；每点 [id][ctrl(valid|op|ch)][hour]
 * [min][loop][year BE][mon][day]，loop=0 单次按 date，≠0 按星期位图(bit0=周日)。
 * 倒计时/循环/随机/点动：旧 BLE 单点结构实现(protocol_gen)，按
 * SOCK_TIMER_*_EN 宏裁剪，默认关闭。
 */
#ifndef __SOCKET_TIMER_H__
#define __SOCKET_TIMER_H__

#include <stdbool.h>
#include <stdint.h>
#include "protocol_gen.h"      /* set_count_down_t / set_cycle_timer_t / ... */
#include "socket_app_config.h"
#include "socket_channel.h"    /* sock_src_t */

#ifdef __cplusplus
extern "C" {
#endif

/** 初始化：载入定时参数(标准/循环/随机/点动恢复，倒计时不恢复)。在 socket_channel_init 之后调用。 */
void socket_timer_init(void);

/** 周期定时引擎(约 50ms~1s 调用)：倒计时到期 + 标准定时/循环/随机按墙钟评估。 */
void socket_timer_tick(uint32_t now_ms);

/** MQTT 上线(连接/重连)时调用：全量上报标准定时列表(无点时上报 "")。 */
void socket_timer_on_mqtt_online(void);

/* ---- 标准定时(DP44, base64 N×9B/点全量覆盖；见 timer_dp_protocol_v1.0.1.md) ---- */
/**
 * @brief 全量覆盖标准定时表。
 * @param raw  解码后的字节流(raw 布局 = N×9B，字段大端/位段见协议文档)。
 * @param len  字节数；非 9 的倍数整体拒绝。逐点校验：非法点(hour/min/日期/通道
 *             越界)跳过打日志；单次定时日期(或当天时刻)已过 → 保留该点但 valid=0。
 *             处理完成后持久化 KV 并上报"实际生效列表"。
 * @note  len==0 等效清空(同 socket_timer_task_clear)。
 */
void socket_timer_task_set(const uint8_t *raw, uint16_t len, sock_src_t src);

/** 清空全部标准定时点("" 下发/恢复出厂)。持久化并上报 ""。 */
void socket_timer_task_clear(sock_src_t src);

/** 当前标准定时表 → base64 字符串(物模型 timer 属性值)。返回静态缓冲；无点时 ""。 */
const char *socket_timer_task_b64(void);

/* ---- 倒计时 ---- */
void socket_timer_set_countdown(const set_count_down_t *cd, sock_src_t src);
bool socket_timer_get_countdown_remaining(set_count_down_t *out);   /* true=进行中 */

/* ---- 循环定时 ---- */
void socket_timer_set_cycle(const set_cycle_timer_t *c, sock_src_t src);
void socket_timer_get_cycle(set_cycle_timer_t *out);

/* ---- 随机定时 ---- */
void socket_timer_set_random(const set_random_timer_t *r, sock_src_t src);
void socket_timer_get_random(set_random_timer_t *out);

/* ---- 点动 ---- */
void socket_timer_set_inching(const set_inching_sw_t *i, sock_src_t src);
void socket_timer_get_inching(set_inching_sw_t *out);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_TIMER_H__ */

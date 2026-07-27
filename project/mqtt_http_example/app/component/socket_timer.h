/**
 * @file socket_timer.h
 * @brief 定时引擎：倒计时 / 循环 / 随机 / 点动。
 *
 * 对应涂鸦 application_components/app_elec_timer
 * (app_elec_timer_countdown / cycle / random / delay_off)。
 * - 倒计时：相对时长，到点开/关指定通道(不依赖 SNTP，断电丢失)。
 * - 循环：窗口内按 on_time/off_time 交替(依赖 SNTP 墙钟)。
 * - 随机：窗口内随机翻转通断(防盗占空，依赖 SNTP)。
 * - 点动：存参+上报，执行需按键触发。
 */
#ifndef __SOCKET_TIMER_H__
#define __SOCKET_TIMER_H__

#include <stdbool.h>
#include <stdint.h>
#include "protocol_gen.h"      /* set_count_down_t / set_cycle_timer_t / ... */
#include "socket_channel.h"    /* sock_src_t */

#ifdef __cplusplus
extern "C" {
#endif

/** 初始化：载入循环/随机/点动参数(倒计时不恢复)。在 socket_channel_init 之后调用。 */
void socket_timer_init(void);

/** 周期定时引擎(约 50ms~1s 调用)：倒计时到期 + 循环/随机按墙钟评估。 */
void socket_timer_tick(uint32_t now_ms);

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

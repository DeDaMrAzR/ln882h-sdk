/**
 * @file socket_param.h
 * @brief 插座参数持久化管理(同步 + 延时异步防抖)。
 *
 * 业务层(socket_dev)只与本模块交互，不直接碰 ln_kv。
 *
 * - 同步：param_set_* 立即落盘(用于低频/一次性写入，如定时参数、电量周期存盘)。
 * - 延时异步(防抖)：param_set_*_later 对同一 key 每次调用刷新倒计时，
 *   期间无新调用则到时落盘一次。适合频繁连击的操作(继电器开关)，避免每次都写 flash。
 *
 * param_tick() 需在主循环周期调用(~50ms)以冲刷到期的延时写。
 */
#ifndef __SOCKET_PARAM_H__
#define __SOCKET_PARAM_H__

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "socket_store.h"   /* STORE_KEY_* 键名 */

#ifdef __cplusplus
extern "C" {
#endif

/** 默认防抖延时：bursty 操作停止 N ms 后再落盘一次。 */
#define PARAM_DEFAULT_DEBOUNCE_MS   3000u

/** 初始化(内部含 KV 就绪检查)。 */
void param_init(void);

/* ---- 同步(立即落盘) ---- */
int  param_set_u8(const char *key, uint8_t v);
int  param_get_u8(const char *key, uint8_t *v, uint8_t def);   /* 未命中写 def，返回 -1 */
int  param_set_blob(const char *key, const void *data, size_t len);
int  param_get_blob(const char *key, void *buf, size_t buf_size);  /* 返回实际长度，0=未命中 */

/* ---- 延时异步(防抖) ---- */
void param_set_u8_later(const char *key, uint8_t v, uint32_t delay_ms);
void param_set_blob_later(const char *key, const void *data, size_t len, uint32_t delay_ms);

/* ---- 周期驱动(主循环 ~50ms 调用)：冲刷到期的延时写 ---- */
void param_tick(uint32_t now_ms);

/** 待落盘的延时写条数(调试/观察用)。 */
uint32_t param_pending_count(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_PARAM_H__ */

/**
 * @file socket_energy.h
 * @brief 电量累计 专用存储模型(append-only 磨损均衡日志)。
 *
 * 设计动机：电量是频繁变化、单调递增的累计值。ln_kv 通用键值引擎每次写都有较大开销
 * (头部/GC/可能擦写整块)，用于电量会过度磨损 flash。本模块用独立的 append 日志：
 *   - 每次落盘只 program 一条 8 字节记录(不擦除)；
 *   - 一个 4KB 扇区写满(512 条)才擦除一次 → 擦除频率 ~1/512；
 *   - 掉电只丢最后一条增量(≤ 周期内累计量)，历史不丢。
 *
 * 存储区：USER 分区首个 4KB 扇区(USER_SPACE_OFFSET)，不进 KV。
 * 累计单位：Wh(u32，足够设备全寿命)；按需上报 kWh。
 */
#ifndef __SOCKET_ENERGY_H__
#define __SOCKET_ENERGY_H__

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 启动时从 flash 加载累计电量(扫描日志取最新有效记录)。 */
void energy_init(void);

/** 按瞬时功率累加(内部按 W·ms 积分进位为 Wh)。每次计量采样调用。 */
void energy_acc_power(float power_w, uint32_t now_ms);

/** 整数 Wh 累加(脉冲计量芯片的增量入账，BL0937 路径使用)。 */
void energy_add_wh(uint32_t wh);

/** 当前累计电量(Wh)。 */
uint32_t energy_get_wh(void);

/** 当前累计电量(kWh)，用于云端上报。 */
float energy_get_kwh(void);

/** 周期/按变化量落盘(append 一条记录)。约 50ms~1s 调用，内部按门控决定是否真正写。 */
void energy_flush_tick(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_ENERGY_H__ */

/**
 * @file socket_meter.h
 * @brief 计量采集 + 上报 + 过充保护 + 故障保护。
 *
 * 对应涂鸦 application_components/app_elec_energy_monitor
 * (app_elec_energy_monitor / app_elec_overcharge / app_elec_fault / upload)。
 * 周期采 hal_meter_read → 累计电量(socket_energy) → 按策略上报(BLE+MQTT)；
 * 过充/故障越限达去抖时长 → 保护性断电 + 告警。
 */
#ifndef __SOCKET_METER_H__
#define __SOCKET_METER_H__

#include <stdbool.h>
#include <stdint.h>
#include "socket_channel.h"   /* sock_src_t */

#ifdef __cplusplus
extern "C" {
#endif

/** 初始化：电量日志加载 + 计量时间戳。在 socket_channel_init 之后调用。 */
void socket_meter_init(void);

/** 周期计量(约 50ms~1s 调用)：采样 + 累计电量 + 上报门控 + 过充/故障看护。 */
void socket_meter_tick(uint32_t now_ms);

/* ---- 读侧 ---- */
float   socket_meter_get_voltage(void);
float   socket_meter_get_current(void);
float   socket_meter_get_power(void);
float   socket_meter_get_energy(void);     /* kWh，由 socket_energy 管理 */

/* ---- 过充 ---- */
void    socket_meter_set_overcharge(bool on, sock_src_t src);
uint8_t socket_meter_get_overcharge(void);

/* ---- 故障(只读，锁定告警；Alarm enum 0..3) ---- */
uint8_t socket_meter_get_fault(void);

/**
 * @brief 故障锁定中(过流/过压/过载/欠压触发后，未恢复正常)。
 *        true 期间任何来源的开继电器请求都会被 socket_channel 拒绝；
 *        电压/电流/功率恢复正常并持续 SOCK_FAULT_RECOVER_MS 后自动解除
 *        (重新武装故障检测，继电器保持 OFF 等待手动再开)。
 */
bool socket_meter_fault_blocked(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_METER_H__ */

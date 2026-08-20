/**
 * @file socket_factory.h
 * @brief 成品产测模块：计量校准 + 产测状态持久化 + 产测 LED 指示。
 *
 * 参考涂鸦 ty_app_elec_factory.c / ty_app_elec_trigger_factory.c：
 * 触发方式同为"上电扫描测试 AP"(涂鸦扫描 tuya_mdev_test1/2，本平台扫描
 * SOCK_FACTORY_WIFI_SSID)——扫到且信号(RSSI)达标即进入产测，未扫到则进入
 * 正常工作模式。
 *
 * 产测流程(标准负载 220.0V/0.392A/86.4W 已接好的前提下)：
 *   1. 全通道 ON(接通标准负载) + LED 快闪(产测中)
 *   2. 稳定 1.5s → hal_meter_calibrate() 采样校准(阻塞 ~7s，系数由驱动写 KV)
 *   3. 成功 → 产测状态 KV 置 SUCCESS + LED 常亮 3s；失败 → FAIL + LED 常灭 3s
 *   4. 全通道 OFF，LED 恢复正常指示
 *
 * 产测状态(NOT_TESTED/TESTING/SUCCESS/FAIL)持久化到 KV(STORE_KEY_MFSTAT)，
 * 重启后可查 socket_factory_status()/socket_factory_tested_ok()。
 *
 * 注意：SOCK_METER_CHIP_STUB(模拟芯片)无校准能力，产测恒 FAIL——真实产线
 * 必须配 BL0937/BL0942 硬件。
 */
#ifndef __SOCKET_FACTORY_H__
#define __SOCKET_FACTORY_H__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 产测状态(KV 持久化)。 */
typedef enum {
    SOCK_FACTORY_NOT_TESTED = 0,   /* 未产测(出厂默认) */
    SOCK_FACTORY_TESTING    = 1,   /* 产测进行中 */
    SOCK_FACTORY_SUCCESS    = 2,   /* 上次产测通过(校准系数有效) */
    SOCK_FACTORY_FAIL       = 3,   /* 上次产测失败 */
} socket_factory_status_t;

/** 初始化：加载 KV 产测状态(在 socket_factory_boot_check 前调用)。 */
void socket_factory_init(void);

/**
 * @brief 上电产测判定：触发 WiFi 扫描并阻塞等待结果(≤SOCK_FACTORY_SCAN_TIMEOUT_MS)。
 *        扫到测试 AP(SOCK_FACTORY_WIFI_SSID)且 RSSI ≥ 阈值 → 启动产测任务，返回 true。
 *        未扫到/信号不足/超时/SOCK_FACTORY_EN=0 → 返回 false(正常工作模式)。
 * @note  须在 wifi sta 启动后、socket_net_cfg_init() 之前调用
 *        (扫描回调会被 net_cfg 覆盖，正好只占用上电这一次)。
 */
bool socket_factory_boot_check(void);

/**
 * @brief 产测 LED 驱动(主循环 ~50ms 调用，优先于正常灯效)。
 * @return true  产测灯效生效(已接管 LED，调用方跳过 hal_led_tick)
 * @return false 无产测灯效(正常指示)
 */
bool socket_factory_led_tick(uint32_t now_ms);

/** 当前产测状态。 */
socket_factory_status_t socket_factory_status(void);

/** 产测模式驻留中(上电扫描命中后置位，直到复位重启才回正常模式)。 */
bool socket_factory_mode_active(void);

/** 产测是否通过(校准系数可信)。供"未校准按键防呆"等策略使用。 */
bool socket_factory_tested_ok(void);

/**
 * @brief 按键防呆：使能计量(SOCK_METER_ENABLE=1)且产测未通过时返回 true，
 *        此时按键功能不生效(产测触发手势不受影响)。
 *        由 SOCK_FACTORY_KEY_GUARD_EN 控制；计量关闭或产测通过则恒 false。
 */
bool socket_factory_key_blocked(void);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_FACTORY_H__ */

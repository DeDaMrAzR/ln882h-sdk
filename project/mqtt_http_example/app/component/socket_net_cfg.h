/**
 * @file socket_net_cfg.h
 * @brief BLE 配网模块：凭据持久化 + 配网状态机 + 上电回连/配网判定。
 *
 * 流程（《BLE通讯协议-电工类产品.md》第七节）：
 *   APP 连接 BLE → 握手(0x00/0x01) → 0x10 请求 AP 列表(设备扫描后多帧上报)
 *   → 0x11 下发 SSID → 0x12 下发密码 → 设备自动连接 WiFi
 *   → APP 轮询 0x13(配网状态)/0x14(WiFi状态)/0x15(MQTT状态) 直到云端在线。
 *
 * 凭据保存时机：WiFi 连接成功(拿到 IP)后写入 KV(STORE_KEY_SSID/WPWD)；
 * 下次上电 socket_net_cfg_has_creds() 命中 → 直接回连，不再进配网态。
 *
 * 解绑(0x0D)删除配网信息；恢复出厂(0x0E)额外清除用户数据后重启。
 *
 * 配网指令 Payload 定义(协议文档未细化，固件侧按本文件实现，APP/测试脚本对齐)：
 *   0x10 下行: 空。上行每 AP 一帧: [index][total][auth][rssi(补码)][ssid_len][ssid...]
 *              auth: wifi_auth_mode_t 原始值(0=开放 2=WPA-PSK 3=WPA2-PSK 4=WPA/WPA2 6=WPA3 7=WPA2/WPA3)；
 *              结束帧: [0xFF][total]，其后无字段。
 *   0x11 下行: payload = SSID 字节串(1..32，帧 LEN 即长度)。上行: [status](0=ok)。
 *   0x12 下行: payload = 密码字节串(0..64，开放网络可空)。上行: [status]。
 *              SSID/密码均收到后自动发起连接。
 *   0x13 上行: [state] 0=未配网 1=配网中 2=WiFi已连 3=云端已连。
 *   0x14 上行: [state] 0=未连接 1=连接中 2=已连(GOT IP) 3=失败。
 *   0x15 上行: [state] 0=未连接 1=已连接。
 *   0x09 上行: [ip 4B 网络序]，无 IP 时全 0。
 *   0x0A 上行: [rssi 1B 补码]。
 *   0x0D 下行: 空/任意。上行: [status]。动作: 清除配网凭据(保留用户设置)。
 *   0x0E 下行: 空/任意。上行: [status]。动作: 恢复出厂(清全部 KV)后重启。
 */
#ifndef __SOCKET_NET_CFG_H__
#define __SOCKET_NET_CFG_H__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*===========================================================================*/
/* 配网相关指令码(0x0D~0x15，手写段；业务指令见 protocol_gen.h)                */
/*===========================================================================*/
#define NETCFG_CMD_SET_BIND_STATE       0x0Du   /* 解绑：删配网信息，保留用户设置 */
#define NETCFG_CMD_RESET_DEVICE         0x0Eu   /* 恢复出厂：清全部配置+用户数据 */
#define NETCFG_CMD_GET_DEVICE_IP        0x09u   /* 查设备 IP(配网成功后 APP 显示用) */
#define NETCFG_CMD_GET_WIFI_RSSI        0x0Au   /* 查 WiFi RSSI(协议允许未握手查询) */
#define NETCFG_CMD_UPDATE_AP_LIST       0x10u   /* 请求设备扫描并上报 AP 列表 */
#define NETCFG_CMD_SET_WIFI_SSID        0x11u   /* 下发 WiFi SSID */
#define NETCFG_CMD_SET_WIFI_PASSWORD    0x12u   /* 下发 WiFi 密码 */
#define NETCFG_CMD_GET_PROVISION_STATE  0x13u   /* 读配网状态 */
#define NETCFG_CMD_GET_WIFI_CONNECT_STATE 0x14u /* 读 WiFi 连接状态 */
#define NETCFG_CMD_GET_MQTT_CONNECT_STATE 0x15u /* 读 MQTT 连接状态 */

/* 配网状态(0x13 响应值) */
#define NETCFG_STATE_IDLE           0u   /* 未配网(无凭据) */
#define NETCFG_STATE_CONFIGURING    1u   /* 配网中(已收 SSID/密码，连接中) */
#define NETCFG_STATE_WIFI_OK        2u   /* WiFi 已连(拿到 IP，凭据已存 KV) */
#define NETCFG_STATE_CLOUD_OK       3u   /* 云端已连(配网完成) */

/* WiFi 连接状态(0x14 响应值) */
#define NETCFG_WIFI_IDLE            0u
#define NETCFG_WIFI_CONNECTING      1u
#define NETCFG_WIFI_GOT_IP          2u
#define NETCFG_WIFI_FAIL            3u

/*===========================================================================*/
/* 对外接口                                                                   */
/*===========================================================================*/

/**
 * @brief 初始化：加载 KV 凭据、注册 WiFi 事件回调。
 *        在 usr_app 完成 wifi_manager_init + sta_start 之后调用。
 */
void socket_net_cfg_init(void);

/** 是否已保存配网凭据(上电判定回连/配网)。 */
bool socket_net_cfg_has_creds(void);

/** 用当前凭据(RAM 优先，否则 KV)发起 WiFi 连接。wifi 就绪前调用会记为 pending。 */
void socket_net_cfg_connect(void);

/** WiFi 硬件已就绪(sta_start 完成)，冲刷 pending 的连接。由 usr_app 调用。 */
void socket_net_cfg_wifi_ready(void);

/** 当前配网状态(0x13 响应值)。 */
uint8_t socket_net_cfg_get_state(void);

/**
 * @brief BLE 配网指令处理(含组响应帧)。由 socket_proto 分发(0x09/0x0A/0x0D~0x15)。
 * @note  须在握手成功后调用(0x0A 例外，协议允许未握手查询 RSSI)。
 */
void socket_net_cfg_on_ble_cmd(uint8_t cmd, const uint8_t *payload, uint8_t len);

/** 主循环周期调用(~50ms)：WiFi 连接结果监测、重连、AP 列表节流上报。 */
void socket_net_cfg_tick(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_NET_CFG_H__ */

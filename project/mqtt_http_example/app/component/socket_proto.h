/**
 * @file socket_proto.h
 * @brief BLE 协议胶水层：A0/A1 帧解析、握手、分发到 socket_dev；设备→手机通知。
 *
 * 不修改生成的 protocol_gen.c(其 protocol_dispatch 含 TODO 且会被重生成)；
 * 本文件自行 parse_frame 后按 cmd 调用生成的 *_unpack + socket_dev_set_*。
 */
#ifndef __SOCKET_PROTO_H__
#define __SOCKET_PROTO_H__

#include <stdbool.h>
#include <stdint.h>
#include "socket_app_config.h"   /* SOCK_TM_LEGACY_EN 等 */

#ifdef __cplusplus
extern "C" {
#endif

/** 初始化(创建加密会话锁)。在 usr_app 任务入口最早调用一次。 */
void socket_proto_init(void);

/** BLE 断连回调：销毁握手状态与加密会话(session_key/seq，融合版 §8.7)。
 * 由 usr_ble_app 断连事件调用。 */
void socket_proto_on_ble_disconnected(void);

/** 由 usr_ble_app 写回调调用：握手 + 解析 + 分发到 socket_dev(SRC=BLE)。 */
void socket_proto_on_ble_rx(const uint8_t *data, uint16_t len);

/**
 * 组 0xA1(上行响应)帧并经 TX Notify 发出(CRC/帧格式同 socket_proto 内部)。
 * 供 socket_net_cfg 等模块回配网/查询类响应。
 */
void socket_proto_send_response(uint8_t cmd, const uint8_t *payload, uint8_t len);

/* 设备→手机 通知(BLE 未连接/CCCD 未开则丢弃)。MQTT/本地变更时调用。 */
void socket_proto_notify_switch(bool on);
void socket_proto_notify_channel(uint8_t ch, bool on);          /* ch: 1/2 */
void socket_proto_notify_meter(uint16_t cur, uint16_t vol, uint16_t pwr, uint16_t eng);
void socket_proto_notify_fault(uint8_t code);

/* 定时参数 → hex 字符串(旧物模型 string 属性方案A，SOCK_TM_LEGACY_EN=1 时编译)。返回静态缓冲。 */
#if SOCK_TM_LEGACY_EN
const char *socket_proto_cycle_to_hex(void);
const char *socket_proto_random_to_hex(void);
const char *socket_proto_inching_to_hex(void);
#endif

/** 由 usr_ble_app.c 提供：把整帧字节经 TX Notify 发出(无订阅者时丢弃)。 */
void usr_ble_send(const uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* __SOCKET_PROTO_H__ */

/**
 * @file    pegasus_demo.h
 * @author  LN882H user
 * @brief   涂鸦 Pegasus 无感配网 —— 应用层 802.11 管理帧收发例程
 *
 * 角色:
 *   PEGASUS_ROLE_SERVER  已配网设备: 已关联路由器的 STA,
 *                        - 应用层接收 Probe Request  (ln_wifi_mgnt_cb_set, monitor 模式)
 *                        - 应用层发送 Probe Response / Beacon (wifi_send_80211_mgmt_raw_frame)
 *   PEGASUS_ROLE_CLIENT  待配网设备: 未关联路由器的 STA,
 *                        - 应用层发送 Probe Request
 *                        - 应用层接收 Probe Response / Beacon
 *
 * 双方通过 Vendor Specific IE (OUI: 68:57:2D) 交换数据。
 * 本例程仅演示空口收发通路, 配网数据为明文 —— 量产必须加密!
 */
#ifndef __PEGASUS_DEMO_H__
#define __PEGASUS_DEMO_H__

#include <stdint.h>
#include "ln_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- VSIE(Vendor Specific IE) 定义 ---------------- */
#define PEGASUS_VSIE_OUI            {0x68, 0x57, 0x2D}   /* 涂鸦 OUI */

/* VSIE 内 msg type 定义 */
#define PEG_MSG_PROBE_REQ           0x01    /* client -> server: uuid(6B) + nonce(4B)              */
#define PEG_MSG_BEACON              0x02    /* server beacon:   state(1B)                          */
#define PEG_MSG_PROBE_RSP           0x03    /* server -> client: nonce(4B) + state(1B) + data      */

#define PEGASUS_VSIE_PAYLOAD_MAX    (64)    /* VSIE 业务 payload 最大长度 */

/* ---------------- Server 角色配置 ---------------- */
#define PEG_SRV_BEACON_PERIOD_MS    (102)   /* 周期发送 raw beacon, 约 100TU */

/* ---------------- Client 角色配置 ---------------- */
#define PEG_CLT_CH_MIN              (1)
#define PEG_CLT_CH_MAX              (13)    /* CN 信道 1~13 */
#define PEG_CLT_DWELL_MS            (300)   /* 每信道驻留时间 */
#define PEG_CLT_MAX_ROUNDS          (10)    /* 扫描轮数 */

/* NOTE: 必须用宏而不是 enum —— usr_app.c 里用 #if 比较,
 * 预处理器不认识枚举名, 未定义标识符会被替换成 0,
 * 导致 (CLIENT == SERVER) 恒为真, 两个角色都会编译成 SERVER 分支! */
#define PEGASUS_ROLE_CLIENT         0
#define PEGASUS_ROLE_SERVER         1

typedef struct {
    uint8_t  server_mac[6];
    uint8_t  channel;
    uint8_t  nonce[4];
    uint8_t  data[PEGASUS_VSIE_PAYLOAD_MAX];
    uint8_t  data_len;
    uint8_t  found_beacon   : 1;    /* 收到带指定 OUI 的 Beacon   */
    uint8_t  found_rsp      : 1;    /* 收到 nonce 匹配的 Probe Rsp */
} pegasus_client_result_t;

/**
 * @brief 启动 Server 角色(前提: STA 已关联路由器)
 *        - monitor 模式收 Probe Request
 *        - 定时器周期发送 raw Beacon
 * @return WIFI_ERR_NONE 成功
 */
int pegasus_server_start(void);
int pegasus_server_stop(void);

/**
 * @brief 设置下发给 client 的配网数据(demo 明文, 量产需加密)
 */
int pegasus_server_set_data(const uint8_t *data, uint8_t len);

/**
 * @brief 启动 Client 角色(前提: STA 已 start, 无需关联路由器)
 *        - 创建信道扫描任务: 发 Probe Request + 收 Beacon/Probe Response
 * @return WIFI_ERR_NONE 成功
 */
int pegasus_client_start(void);
int pegasus_client_stop(void);

/**
 * @brief 获取 Client 扫描结果(未发现时 found 位为 0)
 */
const pegasus_client_result_t *pegasus_client_result_get(void);

#ifdef __cplusplus
}
#endif
#endif /* __PEGASUS_DEMO_H__ */

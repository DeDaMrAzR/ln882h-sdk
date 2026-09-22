/**
 * @file socket_net_cfg.c
 * @brief BLE 配网模块实现：凭据 KV 持久化 + WiFi 连接状态机 + 配网 BLE 指令。
 *
 * 数据流：
 *   socket_proto(握手后) --0x09/0x0A/0x0D~0x15--> socket_net_cfg_on_ble_cmd()
 *   0x11/0x12 收齐 SSID+密码 → wifi_sta_connect() → tick 监测 netdev_got_ip()
 *   拿到 IP → 凭据写 KV(STORE_KEY_SSID/WPWD) → 之后 onenet_is_connected() → 云端在线。
 *   上电：usr_app 判 has_creds() → 有则 connect()(回连)，无则等 BLE 配网。
 *
 * AP 列表：0x10 触发 wifi_sta_scan → 扫描完成回调缓存(≤20 条) →
 *   tick 按 NETCFG_AP_SEND_GAP_MS 逐帧 Notify 上报(流控，防 BLE 缓冲溢出)。
 */

#include "socket_net_cfg.h"
#include "socket_app_config.h"  /* SOCK_DEV_WIFI_SSID/PWD 开发期回退 */
#include "socket_proto.h"      /* socket_proto_send_response */
#include "socket_store.h"
#include "socket_factory.h"    /* 产测模式驻留：拒绝配网指令 */

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/ln_psk_calc.h"
#include "utils/reboot_trace/reboot_trace.h"
#include "ln_utils.h"

#include "wifi.h"
#include "ln_wifi_err.h"      /* WIFI_ERR_NONE */
#include "wifi_manager.h"
#include "netif/ethernetif.h"
#include "onenet.h"

#include <string.h>

/*===========================================================================*/
/* 参数                                                                       */
/*===========================================================================*/
#define NETCFG_SSID_MAX         33u
#define NETCFG_PWD_MAX          65u
#define NETCFG_AP_CACHE_MAX     20u      /* 扫描结果缓存条数(上报用) */
#define NETCFG_AP_SEND_GAP_MS   60u      /* AP 上报帧间隔(BLE 流控) */
#define NETCFG_RETRY_MS         (15u * 1000u)  /* 连接失败重试间隔 */
#define NETCFG_SSID_MAX_LEN_FIELD  (NETCFG_SSID_MAX + 1u)

/* WiFi 断开后凭据仍在时的自动重连(由 wifi_manager 内部重试，这里仅维护状态) */

/*===========================================================================*/
/* 状态                                                                       */
/*===========================================================================*/
typedef struct {
    uint8_t  ssid[NETCFG_SSID_MAX + 1u];
    uint8_t  pwd[NETCFG_PWD_MAX + 1u];
    uint8_t  ssid_len;
    uint8_t  pwd_len;
    bool     valid;              /* ssid 非空即有效 */
} netcfg_creds_t;

typedef struct {
    int8_t   rssi;
    uint8_t  auth;               /* wifi_auth_mode_t 原始值(0=open 2=WPA 3=WPA2...) */
    uint8_t  bssid[6];           /* AP 的 MAC(0x10 上报帧含 bssid) */
    char     ssid[NETCFG_SSID_MAX + 1u];
} ap_cache_t;

static netcfg_creds_t s_creds;
static uint8_t  s_wifi_state = NETCFG_WIFI_IDLE;    /* 0x14 响应值 */
static uint8_t  s_prov_state = NETCFG_STATE_IDLE;   /* 0x13 响应值 */
/* 回连模式：true=凭据已验证(KV/开发回退/本次配网成功)，tick 允许失败自动重试；
 * false=BLE 配网会话中(0x11 之后未成功)，连接仅由 0x11+0x12 收齐触发，
 * tick 不发起连接——避免盲目重连与配网流程(重输密码/0x10 扫描)互相干扰。 */
static bool     s_reconnect_mode = false;
static bool     s_wifi_ready = false;                /* usr_app 完成 sta_start */
static bool     s_connect_pending = false;           /* wifi 未就绪时的待连接 */
static uint32_t s_retry_at_ms = 0u;                  /* 失败重连时间点 */
static bool     s_creds_saved = false;               /* 本次连接成功已写 KV */

static ap_cache_t      s_ap_cache[NETCFG_AP_CACHE_MAX];
static volatile uint8_t s_ap_total    = 0u;         /* 本轮扫描到的 AP 数 */
static volatile uint8_t s_ap_send_idx = 0xFFu;      /* 0xFF=非上报中 */
static uint32_t         s_ap_last_send_ms = 0u;
static volatile bool    s_scan_pending = false;     /* 0x10 发起的扫描进行中(过滤连接流程等无关扫描完成事件) */

static uint8_t s_psk_value[40] = {0};               /* WPA PSK(连接用) */

/*===========================================================================*/
/* 内部：WiFi 连接                                                             */
/*===========================================================================*/
static void netcfg_sta_connect(void)
{
    wifi_sta_connect_t conn;
    static wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
    };

    if (!s_creds.valid) {
        return;
    }

    memset(&conn, 0, sizeof(conn));
    conn.ssid  = (char *)s_creds.ssid;
    conn.pwd   = (char *)((s_creds.pwd_len > 0u) ? s_creds.pwd : "");
    conn.bssid = NULL;

    conn.psk_value = NULL;
    if (s_creds.pwd_len > 0u) {
        if (0 == ln_psk_calc((const char *)s_creds.ssid, (const char *)s_creds.pwd,
                             s_psk_value, sizeof(s_psk_value))) {
            conn.psk_value = s_psk_value;
        }
    }

    s_wifi_state = NETCFG_WIFI_CONNECTING;
    if (s_prov_state == NETCFG_STATE_IDLE) {
        s_prov_state = NETCFG_STATE_WIFI_CONNECTING;
    }
    LOG(LOG_LVL_INFO, "[netcfg] connect ssid:\"%s\"(%u B pwd)\r\n",
        (const char *)s_creds.ssid, (unsigned)s_creds.pwd_len);

    wifi_sta_connect(&conn, &scan_cfg);
}

static void netcfg_clear_creds_ram(void)
{
    memset(&s_creds, 0, sizeof(s_creds));
    s_creds_saved = false;
}

/*===========================================================================*/
/* WiFi 事件回调(上下文：wifi_manager 任务)                                    */
/* 注意：SCAN_COMPLETE 是驱动层"任意扫描结束"事件——wifi_sta_connect 连接前的
 * 扫描、失败重试的扫描都会触发。仅处理 0x10 发起的扫描(s_scan_pending)，
 * 避免无关扫描把 s_ap_send_idx 重置导致 AP 列表重复上报。                  */
/*===========================================================================*/
static void netcfg_scan_complete_cb(void *arg)
{
    ln_list_t *list = NULL;
    uint8_t node_count = 0u;
    ap_info_node_t *pnode;
    uint8_t n = 0u;

    LN_UNUSED(arg);

    if (!s_scan_pending) {
        LOG(LOG_LVL_INFO, "[netcfg] scan complete ignored (not requested by 0x10)\r\n");
        return;
    }
    s_scan_pending = false;

    wifi_manager_ap_list_update_enable(LN_FALSE);
    wifi_manager_get_ap_list(&list, &node_count);

    LN_LIST_FOR_EACH_ENTRY(pnode, ap_info_node_t, list, list)
    {
        if (n >= NETCFG_AP_CACHE_MAX) {
            break;
        }
        const char *ssid = pnode->info.ssid;
        size_t sl = strlen(ssid);
        if (sl > NETCFG_SSID_MAX) {
            sl = NETCFG_SSID_MAX;
        }
        //过滤无名称的设备
        if(0 == sl)
            continue;
        memcpy(s_ap_cache[n].ssid, ssid, sl);
        s_ap_cache[n].ssid[sl] = '\0';
        s_ap_cache[n].rssi = pnode->info.rssi;
        s_ap_cache[n].auth = (uint8_t)pnode->info.authmode;
        memcpy(s_ap_cache[n].bssid, pnode->info.bssid, 6u);
        n++;
    }

    wifi_manager_ap_list_update_enable(LN_TRUE);

    s_ap_total    = n;
    s_ap_send_idx = 0u;    /* 交由 tick 逐帧上报 */
    LOG(LOG_LVL_INFO, "[netcfg] scan done, %u AP, reporting...\r\n", (unsigned)n);
}

static void netcfg_connect_failed_cb(void *arg)
{
    LN_UNUSED(arg);
    s_wifi_state = NETCFG_WIFI_FAIL;
    s_retry_at_ms = (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS
                    + NETCFG_RETRY_MS;
    LOG(LOG_LVL_WARN, "[netcfg] wifi connect failed, retry later\r\n");
}

/*===========================================================================*/
/* 对外接口                                                                   */
/*===========================================================================*/
void socket_net_cfg_init(void)
{
    int len;

    memset(&s_creds, 0, sizeof(s_creds));

    len = store_get_blob(STORE_KEY_SSID, s_creds.ssid, NETCFG_SSID_MAX);
    if (len > 0) {
        s_creds.ssid_len = (uint8_t)((len > (int)NETCFG_SSID_MAX) ? NETCFG_SSID_MAX : len);
        s_creds.ssid[s_creds.ssid_len] = 0u;
    }
    len = store_get_blob(STORE_KEY_WPWD, s_creds.pwd, NETCFG_PWD_MAX);
    if (len > 0) {
        s_creds.pwd_len = (uint8_t)((len > (int)NETCFG_PWD_MAX) ? NETCFG_PWD_MAX : len);
        s_creds.pwd[s_creds.pwd_len] = 0u;
    }
    s_creds.valid = (s_creds.ssid_len > 0u);
    s_creds_saved = s_creds.valid;   /* KV 里已有即视为已保存 */

    /* 开发期回退：KV 无凭据时用编译期固定凭据(不写 KV)，由 SOCK_DEV_WIFI_EN 统一开关。 */
    if (!s_creds.valid && (SOCK_DEV_WIFI_SSID[0] != '\0')) {
        uint8_t sl = 0u, pl = 0u;
        while ((sl < NETCFG_SSID_MAX) && (SOCK_DEV_WIFI_SSID[sl] != '\0')) {
            s_creds.ssid[sl] = (uint8_t)SOCK_DEV_WIFI_SSID[sl];
            sl++;
        }
        s_creds.ssid[sl] = 0u;
        s_creds.ssid_len = sl;
        while ((pl < NETCFG_PWD_MAX) && (SOCK_DEV_WIFI_PWD[pl] != '\0')) {
            s_creds.pwd[pl] = (uint8_t)SOCK_DEV_WIFI_PWD[pl];
            pl++;
        }
        s_creds.pwd[pl] = 0u;
        s_creds.pwd_len  = pl;
        s_creds.valid    = true;
        s_creds_saved    = true;     /* 不写 KV */
        LOG(LOG_LVL_INFO, "[netcfg] dev fallback creds \"%s\" (kv empty)\r\n",
            (const char *)s_creds.ssid);
    }

    s_wifi_state  = NETCFG_WIFI_IDLE;
    s_prov_state  = s_creds.valid ? NETCFG_STATE_WIFI_CONNECTING : NETCFG_STATE_IDLE;
    s_reconnect_mode = s_creds.valid;   /* 上电有凭据=回连模式；否则等 BLE 配网 */
    s_ap_send_idx = 0xFFu;

    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_SCAN_COMPLETE, netcfg_scan_complete_cb);
    wifi_manager_reg_event_callback(WIFI_MGR_EVENT_STA_CONNECT_FAILED, netcfg_connect_failed_cb);

    LOG(LOG_LVL_INFO, "[netcfg] init: creds %s (ssid \"%s\")\r\n",
        s_creds.valid ? "FOUND" : "none",
        s_creds.valid ? (const char *)s_creds.ssid : "");
}

bool socket_net_cfg_has_creds(void)
{
    return s_creds.valid;
}

void socket_net_cfg_connect(void)
{
    if (!s_wifi_ready) {
        s_connect_pending = true;   /* 等 sta_start 完成后冲刷 */
        return;
    }
    netcfg_sta_connect();
}

void socket_net_cfg_wifi_ready(void)
{
    s_wifi_ready = true;
    if (s_connect_pending) {
        s_connect_pending = false;
        netcfg_sta_connect();
    }
}

uint8_t socket_net_cfg_get_state(void)
{
    return s_prov_state;
}

/*===========================================================================*/
/* BLE 配网指令处理                                                            */
/*===========================================================================*/
static void netcfg_cmd_update_ap_list(void)
{
    static wifi_scan_cfg_t scan_cfg = {
        .channel   = 0,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = 20,
    };
    /* 正在上报中则忽略重复请求 */
    if (s_ap_send_idx != 0xFFu) {
        return;
    }
    /* 融合版 10.6.1：先回 ACK(0x00=已开始扫描)，扫描完成后逐帧上报。 */
    {
        uint8_t ack = 0x00u;
        socket_proto_send_response(NETCFG_CMD_UPDATE_AP_LIST, &ack, 1u);
    }
    s_ap_total = 0u;
    s_scan_pending = true;              /* 标记 0x10 发起，回调只认这次扫描 */
    if (wifi_sta_scan(&scan_cfg) != WIFI_ERR_NONE) {
        s_scan_pending = false;         /* 发起失败：清标志，允许下次重试 */
        LOG(LOG_LVL_ERROR, "[netcfg] AP scan trigger failed\r\n");
        return;
    }
    LOG(LOG_LVL_INFO, "[netcfg] AP list scan triggered\r\n");
}

/* 一帧 AP 上报(融合版 10.6.1): [ssid_len][ssid][rssi(补码)][bssid(6)][auth]；
 * 扫描完成发空 Payload 帧(LEN=0)。 */
static void netcfg_ap_send_one(uint32_t now_ms)
{
    uint8_t buf[1u + NETCFG_SSID_MAX + 1u + 6u + 1u];
    uint8_t n = 0u;
    uint8_t idx = s_ap_send_idx;

    if ((now_ms - s_ap_last_send_ms) < NETCFG_AP_SEND_GAP_MS) {
        return;
    }
    s_ap_last_send_ms = now_ms;

    if (idx >= s_ap_total) {
        socket_proto_send_response(NETCFG_CMD_UPDATE_AP_LIST, NULL, 0u);   /* 完成帧 */
        s_ap_send_idx = 0xFFu;
        LOG(LOG_LVL_INFO, "[netcfg] AP report done (%u)\r\n", (unsigned)s_ap_total);
        return;
    }

    {
        uint8_t sl = 0u;
        while ((sl < NETCFG_SSID_MAX) && (s_ap_cache[idx].ssid[sl] != '\0')) { sl++; }
        buf[n++] = sl;
        memcpy(&buf[n], s_ap_cache[idx].ssid, sl);
        n = (uint8_t)(n + sl);
    }
    buf[n++] = (uint8_t)(int8_t)s_ap_cache[idx].rssi;    /* 补码 */
    memcpy(&buf[n], s_ap_cache[idx].bssid, 6u);
    n = (uint8_t)(n + 6u);
    buf[n++] = s_ap_cache[idx].auth;
    socket_proto_send_response(NETCFG_CMD_UPDATE_AP_LIST, buf, n);
    s_ap_send_idx = (uint8_t)(idx + 1u);
}

void socket_net_cfg_on_ble_cmd(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    uint8_t resp[8];

    /* 产测模式驻留：不配网不联网，配网指令一律拒绝(复位后才恢复)。 */
    if (socket_factory_mode_active()) {
        LOG(LOG_LVL_WARN, "[netcfg] ble cmd 0x%02X rejected: factory mode\r\n", (unsigned)cmd);
        return;
    }

    switch (cmd) {
    case NETCFG_CMD_GET_DEVICE_IP: {
        /* [ip 4B 网络序]，无 IP 时全 0。 */
        tcpip_ip_info_t info;
        memset(&info, 0, sizeof(info));
        netdev_get_ip_info(NETIF_IDX_STA, &info);
        memcpy(resp, &info.ip.addr, 4u);   /* ip4_addr_t 内存序即网络序 */
        socket_proto_send_response(NETCFG_CMD_GET_DEVICE_IP, resp, 4u);
        break;
    }

    case NETCFG_CMD_GET_WIFI_RSSI: {
        /* [rssi 1B 补码]，查询失败发 0。 */
        int8_t rssi = 0;
        wifi_sta_get_rssi(&rssi);
        resp[0] = (uint8_t)rssi;
        socket_proto_send_response(NETCFG_CMD_GET_WIFI_RSSI, resp, 1u);
        break;
    }

    case NETCFG_CMD_UPDATE_AP_LIST:
        netcfg_cmd_update_ap_list();
        break;

    case NETCFG_CMD_SET_WIFI_SSID: {
        /* SSID：帧 LEN 即长度(1..32)。新配网会话：设 SSID 清旧密码、退出回连模式。 */
        if ((len == 0u) || (len > NETCFG_SSID_MAX)) {
            resp[0] = 1u;   /* 长度非法 */
        } else {
            memcpy(s_creds.ssid, payload, len);
            s_creds.ssid[len] = 0u;
            s_creds.ssid_len  = len;
            s_creds.pwd_len   = 0u;       /* 等新密码 */
            s_creds.valid     = false;    /* 凑齐 SSID+密码才算有效 */
            s_reconnect_mode  = false;    /* 配网会话：tick 不再自动重连 */
            resp[0] = 0u;
            LOG(LOG_LVL_INFO, "[netcfg] ssid set \"%s\"\r\n", (const char *)s_creds.ssid);
        }
        socket_proto_send_response(NETCFG_CMD_SET_WIFI_SSID, resp, 1u);
        break;
    }

    case NETCFG_CMD_SET_WIFI_PASSWORD: {
        /* 密码：0..64 字节(开放网络可空)。收齐 SSID+密码自动连接。 */
        if (len > NETCFG_PWD_MAX) {
            resp[0] = 1u;
        } else {
            if (len > 0u) {
                memcpy(s_creds.pwd, payload, len);
            }
            s_creds.pwd[len] = 0u;
            s_creds.pwd_len  = len;
            resp[0] = 0u;

            if (s_creds.ssid_len > 0u) {
                s_creds.valid = true;
                s_creds_saved = false;    /* 新凭据，连接成功后再写 KV */
                socket_net_cfg_connect();
            } else {
                resp[0] = 2u;   /* 未收到 SSID */
            }
        }
        socket_proto_send_response(NETCFG_CMD_SET_WIFI_PASSWORD, resp, 1u);
        break;
    }

    case NETCFG_CMD_GET_PROVISION_STATE:
        resp[0] = s_prov_state;
        socket_proto_send_response(NETCFG_CMD_GET_PROVISION_STATE, resp, 1u);
        break;

    case NETCFG_CMD_GET_WIFI_CONNECT_STATE:
        /* 融合版 v3：0x14 必须返回布尔值 0x00/0x01(拿到 IP 即已连接)。 */
        resp[0] = (s_wifi_state == NETCFG_WIFI_GOT_IP) ? 1u : 0u;
        socket_proto_send_response(NETCFG_CMD_GET_WIFI_CONNECT_STATE, resp, 1u);
        break;

    case NETCFG_CMD_GET_MQTT_CONNECT_STATE:
        resp[0] = onenet_is_connected() ? 1u : 0u;
        socket_proto_send_response(NETCFG_CMD_GET_MQTT_CONNECT_STATE, resp, 1u);
        break;

    case NETCFG_CMD_SET_BIND_STATE: {
        /* 解绑：删配网凭据(保留用户设置)。 */
        wifi_sta_disconnect();
        netcfg_clear_creds_ram();
        store_del(STORE_KEY_SSID);
        store_del(STORE_KEY_WPWD);
        s_wifi_state = NETCFG_WIFI_IDLE;
        s_prov_state = NETCFG_STATE_IDLE;
        s_reconnect_mode = false;
        resp[0] = 0u;
        socket_proto_send_response(NETCFG_CMD_SET_BIND_STATE, resp, 1u);
        LOG(LOG_LVL_WARN, "[netcfg] unbind: creds cleared\r\n");
        break;
    }

    case NETCFG_CMD_RESET_DEVICE: {
        /* 恢复出厂：清全部业务 KV + 配网凭据，重启。 */
        static const char *const keys[] = {
            STORE_KEY_SWITCH, STORE_KEY_RSTATUS, STORE_KEY_LMODE, STORE_KEY_CLOCK,
            STORE_KEY_OVRCHG, STORE_KEY_REMOTE, STORE_KEY_CYCLE, STORE_KEY_RANDOM,
            STORE_KEY_INCHING, STORE_KEY_TM_TASK, STORE_KEY_METERCAL, STORE_KEY_SSID,
            STORE_KEY_WPWD, "sw_ch1", "sw_ch2", "sw_ch3", "sw_ch4",
            "sw_ch5", "sw_ch6", "sw_ch7", "sw_ch8",
        };
        uint8_t i;
        for (i = 0u; i < (uint8_t)(sizeof(keys) / sizeof(keys[0])); i++) {
            store_del(keys[i]);
        }
        resp[0] = 0u;
        socket_proto_send_response(NETCFG_CMD_RESET_DEVICE, resp, 1u);
        LOG(LOG_LVL_WARN, "[netcfg] factory reset, rebooting...\r\n");
        OS_MsDelay(300u);   /* 让响应帧发出去 */
        ln_chip_reboot();   /* 不返回 */
        break;
    }

    default:
        break;
    }
}

/*===========================================================================*/
/* 周期驱动(主循环 ~50ms)                                                      */
/*===========================================================================*/
void socket_net_cfg_tick(uint32_t now_ms)
{
    /* ---- WiFi 连接结果监测 ---- */
    if (s_wifi_state == NETCFG_WIFI_CONNECTING) {
        if (netdev_got_ip()) {
            s_wifi_state = NETCFG_WIFI_GOT_IP;
            s_reconnect_mode = true;              /* 凭据已验证：转回连模式 */
            if (!s_creds_saved) {
                store_set_blob(STORE_KEY_SSID, s_creds.ssid, s_creds.ssid_len);
                store_set_blob(STORE_KEY_WPWD, s_creds.pwd, s_creds.pwd_len);
                s_creds_saved = true;
                LOG(LOG_LVL_INFO, "[netcfg] wifi ok, creds saved to kv\r\n");
            }
            if (s_prov_state < NETCFG_STATE_WIFI_OK) {
                s_prov_state = NETCFG_STATE_WIFI_OK;
            }
        }
    } else if (s_wifi_state == NETCFG_WIFI_GOT_IP) {
        if (!netdev_got_ip()) {
            s_wifi_state = NETCFG_WIFI_CONNECTING;   /* 掉线重连中 */
            if (s_prov_state > NETCFG_STATE_WIFI_CONNECTING) {
                s_prov_state = NETCFG_STATE_WIFI_CONNECTING;
            }
        }
    } else if (s_wifi_state == NETCFG_WIFI_FAIL) {
        /* 失败自动重试仅限回连模式(凭据已验证)。BLE 配网会话中连接由 APP
         * 重发 0x11/0x12 触发，tick 不发起——避免与重输密码/0x10 扫描干扰。 */
        if (s_reconnect_mode && s_creds.valid && ((int32_t)(now_ms - s_retry_at_ms) >= 0)) {
            netcfg_sta_connect();
        }
    }

    /* ---- 云端状态(仅在 WiFi OK 后有意义)：MQTT 连接中(3) / 配网完成(4) ---- */
    if (s_prov_state >= NETCFG_STATE_WIFI_OK) {
        s_prov_state = onenet_is_connected() ? NETCFG_STATE_CLOUD_OK : NETCFG_STATE_MQTT_CONNECTING;
    }

    /* ---- AP 列表节流上报 ---- */
    if (s_ap_send_idx != 0xFFu) {
        netcfg_ap_send_one(now_ms);
    }
}

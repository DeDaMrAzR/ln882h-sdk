/**
 * @file    pegasus_demo.c
 * @author  LN882H user
 * @brief   涂鸦 Pegasus 无感配网 —— 应用层 802.11 管理帧收发例程
 *
 * 依赖的底层能力(SDK 已具备, 均已核实):
 *   RX: ln_wifi_mgnt_cb_set() + wifi_sta_set_sniffer_cfg(type=1 monitor 模式)
 *       monitor 模式下所有过过滤器的管理帧整帧(含全部IE, 去FCS)回调给应用,
 *       协议栈照常工作(已关联路由器不受影响)。见 wifi_mac/Core/AP-STA/receive.c
 *   TX: wifi_send_80211_mgmt_raw_frame()
 *       应用层自组完整管理帧, FW 原样发射(tx_mgmt_frame), 与关联状态无关。
 *       注意: 该接口同步等待固件应答(超时2s), 绝不能在 ln_wifi_mgnt_cb 回调
 *       (wifi lib 任务上下文)内调用 —— lib 等不到自己的应答会自死锁。
 *       所有发送/信道查询统一收口到独立 TX 任务(见 server_tx_task_entry)。
 *
 * 组帧约定(与 FW prepare_probe_req 一致, 见 wifi_mac/Core/STA/frame_sta.c):
 *   - 帧内容写到最后一个 IE 即可, 不写 FCS;
 *   - 调用发送接口时长度 = 实际写入字节数 + 4 (FCS 由 HW 生成, 长度需计入);
 *   - MAC 头 24B, 帧序号建议软件自增(本例程自增写入, 防 HW 不填时被去重)。
 */
#include <string.h>
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "wifi.h"
#include "ln_wifi_err.h"
#include "pegasus_demo.h"

/*===========================================================================
 *                              802.11 基础定义
 *=========================================================================*/
#define IEEE80211_HDR_LEN           (24)

#define MGMT_SUBTYPE_PROBE_REQ      (0x04)
#define MGMT_SUBTYPE_PROBE_RSP      (0x05)
#define MGMT_SUBTYPE_BEACON         (0x08)

#define IE_ID_SSID                  (0x00)
#define IE_ID_SUP_RATES             (0x01)
#define IE_ID_DS_PARAM              (0x03)
#define IE_ID_VENDOR_SPECIFIC       (0xDD)

/* 1/2/5.5/11 Mbps (basic rate 标志 bit7=1) */
static const uint8_t g_sup_rates[4] = {0x82, 0x84, 0x8B, 0x96};

static const uint8_t g_bcast_mac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const uint8_t g_peg_oui[3]   = PEGASUS_VSIE_OUI;

/* TX 帧序号(软件自增; 若 HW 自动填序号则本值被覆盖, 无副作用) */
static uint16_t g_tx_seq = 0;

/*===========================================================================
 *                          组帧 / 解析 内部工具
 *=========================================================================*/
static uint16_t mgmt_hdr_put(uint8_t *buf, uint8_t subtype,
                             const uint8_t addr1[6], const uint8_t addr2[6], const uint8_t addr3[6])
{
    uint16_t seq = g_tx_seq;

    buf[0] = (uint8_t)(subtype << 4);       /* version=0, type=mgmt, subtype */
    buf[1] = 0x00;
    buf[2] = 0x00;  buf[3] = 0x00;          /* duration */
    memcpy(&buf[4],  addr1, 6);             /* DA  (recv) */
    memcpy(&buf[10], addr2, 6);             /* SA  (tx)   */
    memcpy(&buf[16], addr3, 6);             /* BSSID      */
    buf[22] = (uint8_t)((seq & 0x000F) << 4); /* frag=0, seq 低4位 */
    buf[23] = (uint8_t)((seq >> 4) & 0x00FF);

    g_tx_seq = (uint16_t)((seq + 1) & 0x0FFF);
    return IEEE80211_HDR_LEN;
}

static uint16_t ie_put(uint8_t *buf, uint16_t off, uint8_t eid, const uint8_t *p, uint8_t len)
{
    buf[off++] = eid;
    buf[off++] = len;
    if ((len != 0) && (p != NULL)) {
        memcpy(&buf[off], p, len);
        off += len;
    }
    return off;
}

static uint16_t vsie_put(uint8_t *buf, uint16_t off, uint8_t msg_type, const uint8_t *p, uint8_t len)
{
    uint8_t body[PEGASUS_VSIE_PAYLOAD_MAX + 4];

    memcpy(&body[0], g_peg_oui, 3);         /* OUI  68:57:2D   */
    body[3] = msg_type;                     /* msg type        */
    if ((len != 0) && (p != NULL)) {
        memcpy(&body[4], p, len);
    }
    return ie_put(buf, off, IE_ID_VENDOR_SPECIFIC, body, (uint8_t)(len + 4));
}

/**
 * @brief 在 IE 区域查找指定 OUI 的 VSIE
 * @return 0 命中(msg_type/payload/payload_len 已填充), -1 未命中
 */
static int vsie_find(const uint8_t *ies, uint16_t ies_len, uint8_t *msg_type,
                     uint8_t *payload, uint8_t *payload_len)
{
    uint16_t i = 0;

    while ((i + 2) <= ies_len) {
        uint8_t eid     = ies[i];
        uint8_t ie_len  = ies[i + 1];

        if ((uint16_t)(i + 2 + ie_len) > ies_len) {
            break;                          /* 长度异常, 防越界 */
        }

        if ((eid == IE_ID_VENDOR_SPECIFIC) && (ie_len >= (3 + 1)) &&
            (0 == memcmp(&ies[i + 2], g_peg_oui, 3))) {
            uint8_t n = (uint8_t)(ie_len - 4);
            if (n > *payload_len) {
                n = *payload_len;
            }
            *msg_type = ies[i + 2 + 3];
            memcpy(payload, &ies[i + 2 + 4], n);
            *payload_len = n;
            return 0;
        }
        i = (uint16_t)(i + 2 + ie_len);
    }
    return -1;
}

static inline uint8_t mgmt_subtype_get(const uint8_t *frame)
{
    return (uint8_t)((frame[0] >> 4) & 0x0F);
}

/**
 * @brief 发送应用层自组的管理帧
 * @note  长度 = 实际写入字节数 + 4 (FCS 由 HW 生成, 参见 FW prepare_probe_req 约定)
 */
static int raw_mgmt_send(const uint8_t *frame, uint16_t written_len)
{
    return wifi_send_80211_mgmt_raw_frame((uint8_t *)frame, (int)written_len + 4);
}

/*===========================================================================
 *                        公共: monitor 模式使能
 *=========================================================================*/
/* type=1(monitor) 时 sniffer 回调不会触发, 仅满足接口非 NULL 的要求 */
static void dummy_sniffer_cb(void *buf, uint16_t len, wifi_pkt_type_t type, int8_t rssi_db)
{
    (void)buf; (void)len; (void)type; (void)rssi_db;
}

static int monitor_mode_enable(uint8_t enable)
{
    sniffer_cfg_t cfg = {0};

    cfg.enable      = (int)enable;
    cfg.type        = 1;                    /* 0: sniffer(栈停摆) 1: monitor(栈照常, 管理帧回调应用) */
    cfg.filter_mask = WIFI_SNIFFER_FILTER_MASK_MGMT;

    return wifi_sta_set_sniffer_cfg(&cfg, dummy_sniffer_cb);
}

/*===========================================================================
 *                         Server 角色 (已关联路由器的 STA)
 *=========================================================================*/
typedef struct {
    uint8_t       mac[6];
    uint8_t       cred[PEGASUS_VSIE_PAYLOAD_MAX];
    uint8_t       cred_len;
    volatile uint8_t started;
    volatile uint8_t stop;
    uint64_t      bcn_cnt;
    OS_Thread_t   tx_task;
    /* rx 回调(wifi lib 任务) -> tx 任务: 只写参数+置标志, 回调内严禁任何同步 wifi 调用 */
    volatile uint8_t rsp_pending;           /* 置位必须在数据写完之后 */
    uint8_t       rsp_cli_mac[6];
    uint8_t       rsp_nonce[4];
    uint8_t       rsp_buf[160];             /* 组帧缓冲(仅 tx 任务上下文使用) */
    uint8_t       bcn_buf[160];             /* 组帧缓冲(仅 tx 任务上下文使用) */
} pegasus_srv_t;

static pegasus_srv_t g_srv = {0};

int pegasus_server_set_data(const uint8_t *data, uint8_t len)
{
    /* VSIE payload 上限 64B, 其中 nonce(4)+state(1) 占 5B, 故 cred <= 59B */
    if ((NULL == data) || (0 == len) || (len > (PEGASUS_VSIE_PAYLOAD_MAX - 5))) {
        return WIFI_ERR_INVALID_PARAM;
    }
    memcpy(g_srv.cred, data, len);
    g_srv.cred_len = len;
    return WIFI_ERR_NONE;
}

/* Probe Response: unicast 回给请求者 —— 仅在 tx 任务上下文调用 */
static void server_rsp_build_send(const uint8_t cli_mac[6], const uint8_t nonce[4])
{
    uint8_t  rsp_payload[PEGASUS_VSIE_PAYLOAD_MAX];
    uint8_t  ch  = 0;
    uint8_t  ts[8] = {0};
    uint16_t off;
    uint16_t bi  = 100;                      /* beacon interval, TU */
    uint16_t cap = 0x0001;                   /* ESS */
    uint8_t  ssid[] = "LN-PEGASUS";

    if (WIFI_ERR_NONE != wifi_get_channel(&ch)) {
        ch = 0;
    }

    /* ---- 组 Probe Response ---- */
    off = mgmt_hdr_put(g_srv.rsp_buf, MGMT_SUBTYPE_PROBE_RSP, cli_mac, g_srv.mac, g_srv.mac);
    memcpy(&g_srv.rsp_buf[off], ts, 8); off += 8;                   /* timestamp(HW/真实AP才有意义, 填0) */
    memcpy(&g_srv.rsp_buf[off], &bi, 2);  off += 2;                /* beacon interval */
    memcpy(&g_srv.rsp_buf[off], &cap, 2); off += 2;                /* capability */
    off = ie_put(g_srv.rsp_buf, off, IE_ID_SSID, ssid, (uint8_t)(strlen((const char *)ssid)));
    off = ie_put(g_srv.rsp_buf, off, IE_ID_SUP_RATES, g_sup_rates, sizeof(g_sup_rates));
    off = ie_put(g_srv.rsp_buf, off, IE_ID_DS_PARAM, &ch, 1);

    /* VSIE payload: nonce(4B 回显) + state(1B) + cred */
    memcpy(&rsp_payload[0], nonce, 4);
    rsp_payload[4] = 0x01;                                          /* state: 可配网 */
    memcpy(&rsp_payload[5], g_srv.cred, g_srv.cred_len);
    off = vsie_put(g_srv.rsp_buf, off, PEG_MSG_PROBE_RSP, rsp_payload, (uint8_t)(5 + g_srv.cred_len));

    raw_mgmt_send(g_srv.rsp_buf, off);
}

/* 管理帧接收回调 —— 运行在 wifi lib 任务上下文
 * 只做轻量解析+记录请求。严禁在此调用任何同步 wifi 接口(发送/查信道等):
 * lib 无法应答自己 => 自死锁(实测: rsp wait timeout 每 2s 一条 + HW EC=16
 * rst-pacore 复位, 整个 wifi 子系统挂死, beacon 也停发) */
static void server_mgmt_rx_cb(uint8_t *buf, uint32_t len)
{
    const uint8_t *cli_mac;
    const uint8_t *ies;
    uint16_t      ies_len;
    uint8_t       msg_type = 0;
    uint8_t       payload[PEGASUS_VSIE_PAYLOAD_MAX];
    uint8_t       payload_len = sizeof(payload);

    if ((NULL == buf) || (len < (uint32_t)(IEEE80211_HDR_LEN + 2))) {
        return;
    }
    if (MGMT_SUBTYPE_PROBE_REQ != mgmt_subtype_get(buf)) {
        return;                             /* 其余管理帧(路由器 beacon/probe rsp 等)本角色不处理 */
    }

    /* probe request 无固定字段, IE 紧跟 24B MAC 头 */
    ies     = buf + IEEE80211_HDR_LEN;
    ies_len = (uint16_t)(len - IEEE80211_HDR_LEN);
    cli_mac = &buf[10];                     /* 请求帧的 SA = client MAC */

    if (0 != vsie_find(ies, ies_len, &msg_type, payload, &payload_len)) {
        return;                             /* 非本方案帧 */
    }
    if ((PEG_MSG_PROBE_REQ != msg_type) || (payload_len < (6 + 4))) {
        return;
    }

    LOG(LOG_LVL_INFO, "[peg-srv] ProbeReq from %02X:%02X:%02X:%02X:%02X:%02X, uuid=%02X%02X%02X%02X%02X%02X, nonce=%02X%02X%02X%02X\r\n",
        cli_mac[0], cli_mac[1], cli_mac[2], cli_mac[3], cli_mac[4], cli_mac[5],
        payload[0], payload[1], payload[2], payload[3], payload[4], payload[5],
        payload[6], payload[7], payload[8], payload[9]);
    /* 量产: 此处应把 uuid/nonce 上报云端换取动态密钥后再组加密数据, 此处 demo 直接回填 */

    memcpy(g_srv.rsp_cli_mac, cli_mac, 6);
    memcpy(g_srv.rsp_nonce,   &payload[6], 4);
    g_srv.rsp_pending = 1;                  /* volatile 标志最后置位, 由 tx 任务应答 */
}

/* 周期发送 raw Beacon(FW 不会自动重发 raw 帧, 由 tx 任务定时) —— 仅在 tx 任务上下文调用 */
static void server_beacon_build_send(void)
{
    uint8_t  payload[8] = {0};
    uint8_t  ts[8]      = {0};
    uint8_t  ch = 0;
    uint16_t off;
    uint16_t bi  = 100;
    uint16_t cap = 0x0001;
    uint8_t  ssid[] = "LN-PEGASUS";

    if (WIFI_ERR_NONE != wifi_get_channel(&ch)) {
        ch = 0;
    }

    off = mgmt_hdr_put(g_srv.bcn_buf, MGMT_SUBTYPE_BEACON, g_bcast_mac, g_srv.mac, g_srv.mac);
    memcpy(&g_srv.bcn_buf[off], ts, 8); off += 8;                   /* timestamp */
    memcpy(&g_srv.bcn_buf[off], &bi, 2); off += 2;
    memcpy(&g_srv.bcn_buf[off], &cap, 2); off += 2;
    off = ie_put(g_srv.bcn_buf, off, IE_ID_SSID, ssid, (uint8_t)(strlen((const char *)ssid)));
    off = ie_put(g_srv.bcn_buf, off, IE_ID_SUP_RATES, g_sup_rates, sizeof(g_sup_rates));
    off = ie_put(g_srv.bcn_buf, off, IE_ID_DS_PARAM, &ch, 1);

    payload[0] = 0x01;                                              /* state: 可配网 */
    off = vsie_put(g_srv.bcn_buf, off, PEG_MSG_BEACON, payload, 1);

    g_srv.bcn_cnt++;
    if (0 != raw_mgmt_send(g_srv.bcn_buf, off)) {
        LOG(LOG_LVL_WARN, "[peg-srv] beacon send fail(len=%d)\r\n", off + 4);
    }
}

/*===========================================================================
 * Server 唯一 TX 线程: beacon 周期发送 + Probe Rsp 应答都在此串行发出。
 * (同步接口集中到一个非 wifi-lib 上下文, 从根上避免自死锁;
 *  也避免发送阻塞 FreeRTOS 定时器任务, 拖死系统里其它软件定时器)
 *=========================================================================*/
static void server_tx_task_entry(void *param)
{
    uint32_t last_bcn = (uint32_t)OS_GetTicks();

    (void)param;

    while (!g_srv.stop) {
        if (g_srv.rsp_pending) {
            uint8_t cli_mac[6];
            uint8_t nonce[4];

            memcpy(cli_mac, g_srv.rsp_cli_mac, 6);
            memcpy(nonce,   g_srv.rsp_nonce, 4);
            g_srv.rsp_pending = 0;
            server_rsp_build_send(cli_mac, nonce);
        } else if ((uint32_t)((uint32_t)OS_GetTicks() - last_bcn) >= PEG_SRV_BEACON_PERIOD_MS) {
            last_bcn = (uint32_t)OS_GetTicks();
            server_beacon_build_send();
        }
        OS_MsDelay(5);
    }

    g_srv.started = 0;
    while (1) {
        OS_MsDelay(1000);                   /* 任务保留, 便于扩展重启 */
    }
}

int pegasus_server_start(void)
{
    int ret = WIFI_ERR_NONE;

    if (g_srv.started) {
        return WIFI_ERR_NONE;
    }

    if (WIFI_ERR_NONE == wifi_get_macaddr(STATION_IF, g_srv.mac)) {
        LOG(LOG_LVL_INFO, "[peg-srv] start, mac=%02X:%02X:%02X:%02X:%02X:%02X\r\n",
            g_srv.mac[0], g_srv.mac[1], g_srv.mac[2], g_srv.mac[3], g_srv.mac[4], g_srv.mac[5]);
    }

    /* demo 默认下发数据, 可用 pegasus_server_set_data() 覆盖 */
    if (0 == g_srv.cred_len) {
        pegasus_server_set_data((const uint8_t *)"ssid=HOME;pwd=12345678",
                                (uint8_t)(sizeof("ssid=HOME;pwd=12345678") - 1));
    }

    wifi_sta_set_powersave(WIFI_NO_POWERSAVE);   /* monitor 模式 FW 已禁止 mcu sleep, 显式关 STA 省电防漏帧 */

    ln_wifi_mgnt_cb_set(server_mgmt_rx_cb);      /* 先挂回调再开 monitor, 防漏帧 */
    if (WIFI_ERR_NONE != (ret = monitor_mode_enable(1))) {
        LOG(LOG_LVL_ERROR, "[peg-srv] monitor enable fail(%d)\r\n", ret);
        return ret;
    }

    g_srv.stop = 0;
    if (OS_OK != OS_ThreadCreate(&g_srv.tx_task, "PegSrvTx", server_tx_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, 4 * 256)) {
        LOG(LOG_LVL_ERROR, "[peg-srv] tx task create fail\r\n");
        monitor_mode_enable(0);
        ln_wifi_mgnt_cb_set(NULL);
        return WIFI_ERR_OS_SERVICE;
    }

    g_srv.started = 1;
    return WIFI_ERR_NONE;
}

int pegasus_server_stop(void)
{
    if (!g_srv.started) {
        return WIFI_ERR_NONE;
    }
    g_srv.stop = 1;                         /* tx 任务自行退出并清 started */
    monitor_mode_enable(0);
    ln_wifi_mgnt_cb_set(NULL);
    return WIFI_ERR_NONE;
}

/*===========================================================================
 *                     Client 角色 (未关联路由器的 STA)
 *=========================================================================*/
typedef struct {
    uint8_t                mac[6];
    uint8_t                nonce[4];
    volatile uint8_t       cur_ch;
    volatile uint8_t       started;
    /* 跨线程标志: cb(wifi lib 任务)置位, 扫描任务轮询 —— 必须为 volatile */
    volatile uint8_t       found_beacon;
    volatile uint8_t       found_rsp;
    pegasus_client_result_t result;       /* cb 写入; found_rsp 置位后扫描任务只读 */
    OS_Thread_t            task;
    uint8_t                probe_buf[96];  /* probe req 组帧缓冲(仅扫描任务上下文使用) */
} pegasus_clt_t;

static pegasus_clt_t g_clt = {0};

const pegasus_client_result_t *pegasus_client_result_get(void)
{
    return (const pegasus_client_result_t *)&g_clt.result;
}

/* 管理帧接收回调 —— wifi lib 任务上下文 */
static void client_mgmt_rx_cb(uint8_t *buf, uint32_t len)
{
    uint8_t       subtype;
    const uint8_t *ies;
    uint16_t      ies_len;
    uint8_t       msg_type = 0;
    uint8_t       payload[PEGASUS_VSIE_PAYLOAD_MAX];
    uint8_t       payload_len = sizeof(payload);
    const uint8_t *src_mac;

    if ((NULL == buf) || (len < (uint32_t)(IEEE80211_HDR_LEN + 2))) {
        return;
    }

    subtype = mgmt_subtype_get(buf);
    if ((MGMT_SUBTYPE_BEACON    != subtype) &&
        (MGMT_SUBTYPE_PROBE_RSP != subtype)) {
        return;
    }

    /* beacon/probe rsp 固定参数: timestamp(8)+bi(2)+cap(2) = 12B */
    if (len < (uint32_t)(IEEE80211_HDR_LEN + 12 + 2)) {
        return;
    }

    ies     = buf + IEEE80211_HDR_LEN + 12;
    ies_len = (uint16_t)(len - IEEE80211_HDR_LEN - 12);
    src_mac = &buf[10];                     /* 发送者 SA */

    if (0 != vsie_find(ies, ies_len, &msg_type, payload, &payload_len)) {
        return;                             /* 无本方案 VSIE */
    }

    switch (msg_type) {
        case PEG_MSG_BEACON:
            if (payload_len >= 1) {
                memcpy(g_clt.result.server_mac, src_mac, 6);
                g_clt.result.channel      = g_clt.cur_ch;
                g_clt.result.found_beacon = 1;
                g_clt.found_beacon        = 1;  /* volatile 标志最后置位 */
            }
            break;

        case PEG_MSG_PROBE_RSP:
            /* payload: nonce(4B 回显) + state(1B) + cred; 校验 nonce 绑定本次会话 */
            if ((payload_len >= (4 + 1)) && (0 == memcmp(payload, g_clt.nonce, 4))) {
                memcpy(g_clt.result.server_mac, src_mac, 6);
                g_clt.result.channel   = g_clt.cur_ch;
                g_clt.result.data_len  = (payload_len > 5) ? (uint8_t)(payload_len - 5) : 0;
                if (g_clt.result.data_len > PEGASUS_VSIE_PAYLOAD_MAX - 5) {
                    g_clt.result.data_len = PEGASUS_VSIE_PAYLOAD_MAX - 5;
                }
                memcpy(g_clt.result.data, &payload[5], g_clt.result.data_len);
                g_clt.result.found_rsp = 1;
                g_clt.found_rsp        = 1;  /* volatile 标志最后置位 */
            }
            break;

        default:
            break;
    }
}

/* 发送 Probe Request(广播), VSIE 携带 uuid(本机MAC)+nonce */
static void client_probe_req_send(void)
{
    uint8_t  payload[10];
    uint16_t off;
    uint8_t  ch = g_clt.cur_ch;

    off = mgmt_hdr_put(g_clt.probe_buf, MGMT_SUBTYPE_PROBE_REQ, g_bcast_mac, g_clt.mac, g_bcast_mac);
    off = ie_put(g_clt.probe_buf, off, IE_ID_SSID, NULL, 0);            /* wildcard SSID */
    off = ie_put(g_clt.probe_buf, off, IE_ID_SUP_RATES, g_sup_rates, sizeof(g_sup_rates));
    off = ie_put(g_clt.probe_buf, off, IE_ID_DS_PARAM, &ch, 1);

    memcpy(&payload[0], g_clt.mac, 6);                                   /* uuid = 本机 MAC */
    memcpy(&payload[6], g_clt.nonce, 4);                                 /* nonce          */
    off = vsie_put(g_clt.probe_buf, off, PEG_MSG_PROBE_REQ, payload, 10);

    raw_mgmt_send(g_clt.probe_buf, off);
}

static void client_task_entry(void *param)
{
    uint8_t  ch;
    uint8_t  round;
    uint16_t wait_20ms;

    (void)param;

    LOG(LOG_LVL_INFO, "[peg-clt] scan start, nonce=%02X%02X%02X%02X\r\n",
        g_clt.nonce[0], g_clt.nonce[1], g_clt.nonce[2], g_clt.nonce[3]);

    for (round = 1; round <= PEG_CLT_MAX_ROUNDS; round++) {
        for (ch = PEG_CLT_CH_MIN; ch <= PEG_CLT_CH_MAX; ch++) {
            if (g_clt.found_rsp) {
                goto done;
            }

            g_clt.cur_ch = ch;
            wifi_set_channel(ch);
            client_probe_req_send();

            /* 驻留等待: 等 server 的 Probe Rsp 或 Beacon */
            for (wait_20ms = 0; wait_20ms < (PEG_CLT_DWELL_MS / 20); wait_20ms++) {
                if (g_clt.found_rsp) {
                    goto done;
                }
                OS_MsDelay(20);
            }
        }
        LOG(LOG_LVL_INFO, "[peg-clt] round %d done, not found yet\r\n", round);
    }

done:
    if (g_clt.found_rsp) {
        LOG(LOG_LVL_INFO, "[peg-clt] ===== provisioning data from %02X:%02X:%02X:%02X:%02X:%02X (ch%d) =====\r\n",
            g_clt.result.server_mac[0], g_clt.result.server_mac[1], g_clt.result.server_mac[2],
            g_clt.result.server_mac[3], g_clt.result.server_mac[4], g_clt.result.server_mac[5],
            g_clt.result.channel);
        hexdump(LOG_LVL_INFO, "[peg-clt] cred ", g_clt.result.data, g_clt.result.data_len);
        /* 量产: 此处解密数据 -> wifi_sta_connect() 连路由器 -> 连云激活 */
    } else if (g_clt.found_beacon) {
        LOG(LOG_LVL_INFO, "[peg-clt] server beacon seen, but no probe rsp (ch%d)\r\n", g_clt.result.channel);
    } else {
        LOG(LOG_LVL_INFO, "[peg-clt] server not found\r\n");
    }

    g_clt.started = 0;
    while (1) {
        OS_MsDelay(1000);                   /* 任务保留, 便于扩展重扫 */
    }
}

int pegasus_client_start(void)
{
    static uint8_t s_nonce_seq = 0;

    if (g_clt.started) {
        return WIFI_ERR_NONE;
    }
    memset((void *)&g_clt.result, 0, sizeof(g_clt.result));

    if (WIFI_ERR_NONE != wifi_get_macaddr(STATION_IF, g_clt.mac)) {
        LOG(LOG_LVL_ERROR, "[peg-clt] get mac fail\r\n");
        return WIFI_ERR_INVALID_PARAM;
    }

    /* 简易 nonce: MAC + 递增序号 (demo 用途, 量产应使用随机数) */
    g_clt.nonce[0] = g_clt.mac[4];
    g_clt.nonce[1] = g_clt.mac[5];
    g_clt.nonce[2] = ++s_nonce_seq;
    g_clt.nonce[3] = (uint8_t)(OS_GetTicks() & 0xFF);

    wifi_sta_set_powersave(WIFI_NO_POWERSAVE);

    ln_wifi_mgnt_cb_set(client_mgmt_rx_cb);  /* 先挂回调再开 monitor */
    if (WIFI_ERR_NONE != monitor_mode_enable(1)) {
        LOG(LOG_LVL_ERROR, "[peg-clt] monitor enable fail\r\n");
        return WIFI_ERR_OS_SERVICE;
    }

    if (OS_OK != OS_ThreadCreate(&g_clt.task, "PegClt", client_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, 4 * 256)) {
        monitor_mode_enable(0);
        return WIFI_ERR_OS_SERVICE;
    }

    g_clt.started = 1;
    return WIFI_ERR_NONE;
}

int pegasus_client_stop(void)
{
    if (!g_clt.started) {
        return WIFI_ERR_NONE;
    }
    monitor_mode_enable(0);
    ln_wifi_mgnt_cb_set(NULL);
    /* 扫描任务自行退出扫描循环后挂起, 此处仅关通道 */
    g_clt.started = 0;
    return WIFI_ERR_NONE;
}

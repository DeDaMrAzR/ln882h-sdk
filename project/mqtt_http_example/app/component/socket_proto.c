/**
 * @file socket_proto.c
 * @brief BLE 协议胶水实现：握手(明文/加密)、帧解析分发、加解密、设备→手机通知。
 *
 * 应用层加密(融合版协议第八节，SOCK_BLE_PSK_EN=1 时使能)：
 *   - 0x00 下行 "CCHIP"+nonce_app(8B)(LEN=13) → 设备回 "CCHIP"+xx+yy+nonce_dev(8B)
 *     (LEN=15)，APP 以响应长度判模式(7B=明文 / 15B=加密)；
 *   - 0x01 挑战校验通过 → 双方 HKDF-SHA256(PSK, salt=nonce_app‖nonce_dev,
 *     info="BLE_APP_SESSION") 派生 16B session_key；
 *   - 白名单指令(0x00/0x01/0x0A)恒为明文帧；其余指令 Payload = [seq(4B LE 明文)]
 *     +[AES-128-CTR 密文]，Nonce = seq(4B)+方向(1B: 0x01下行/0x02上行)+0×11；
 *   - 下行 seq 严格递增防重放(§11.2)；断连销毁 session_key(§8.7)。
 */

#include "socket_proto.h"
#include "protocol_gen.h"
#include "socket_app_config.h"
#include "socket_channel.h"
#include "socket_meter.h"
#include "socket_timer.h"
#include "socket_net_cfg.h"
#include "usr_app.h"          /* usr_app_wifi_mac_get(0x0F) */

#include "osal/osal.h"
#include "utils/debug/log.h"

#if SOCK_BLE_PSK_EN
#include "mbedtls/aes.h"
#include "mbedtls/md.h"
#include "mbedtls/hkdf.h"
#endif

#include <string.h>
#include <stdio.h>

#define BLE_FRAME_BUF_MAX   64u

/* 设备唯一标识查询(融合版协议 10.1，复用 0x0E~0x10 间空位)。 */
#define CMD_GET_DEVICE_ID        0x0Fu
#define DEVICE_ID_TYPE_MAC       0x01u   /* 1=MAC 2=SN 3=IMEI */

static bool s_handshake_done = false;
static uint8_t s_shake_xx = 0u;   /* 握手随机挑战(设备生成) */
static uint8_t s_shake_yy = 0u;

#if SOCK_BLE_PSK_EN
#define BLE_ENC_KEY_LEN     16u
#define BLE_NONCE_LEN       8u
#define BLE_DIR_DOWN        0x01u   /* APP→设备 */
#define BLE_DIR_UP          0x02u   /* 设备→APP */
#define BLE_RX_PLAIN_MAX    96u     /* 下行密文解密缓冲(密码 64B 为最大业务下行) */
#define BLE_HKDF_INFO       "BLE_APP_SESSION"

/* 加密会话状态。握手/收包/解密均在 BLE 任务；主动通知(usr_app 任务)会并发
 * 走 ble_send_frame 取 seq/密钥，故 enc 状态用 s_enc_lock 保护。 */
static OS_Mutex_t s_enc_lock;
static bool       s_enc_active  = false;   /* session_key 已建立 */
static bool       s_enc_pending = false;   /* 0x00 已带 nonce_app，等 0x01 派生 */
static uint8_t    s_nonce_app[BLE_NONCE_LEN];
static uint8_t    s_nonce_dev[BLE_NONCE_LEN];
static uint8_t    s_session_key[BLE_ENC_KEY_LEN];
static uint32_t   s_tx_seq       = 0u;      /* 上行 seq，每帧+1(从0起) */
static uint32_t   s_rx_seq_last  = 0u;      /* 下行 seq 防重放(严格递增) */
static bool       s_rx_seq_valid = false;

/* 8.6 白名单：加密会话中仍走明文帧的指令。 */
static bool ble_cmd_is_plaintext(uint8_t cmd)
{
    return (cmd == CMD_SHAKE_BEGIN) || (cmd == CMD_SHAKE_ACK) ||
           (cmd == NETCFG_CMD_GET_WIFI_RSSI);
}

/* session_key = HKDF-SHA256(ikm=PSK, salt=nonce_app‖nonce_dev, info, 16)。 */
static int derive_session_key(void)
{
    static const uint8_t psk[BLE_ENC_KEY_LEN] = SOCK_BLE_PSK;
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    uint8_t salt[BLE_NONCE_LEN * 2u];

    memcpy(salt, s_nonce_app, BLE_NONCE_LEN);
    memcpy(salt + BLE_NONCE_LEN, s_nonce_dev, BLE_NONCE_LEN);
    return mbedtls_hkdf(md, salt, sizeof(salt),
                        psk, sizeof(psk),
                        (const uint8_t *)BLE_HKDF_INFO, sizeof(BLE_HKDF_INFO) - 1u,
                        s_session_key, BLE_ENC_KEY_LEN);
}

/* AES-128-CTR：16B 初始计数块 = seq(4B 小端)+dir(1B)+0×11；mbedtls 按块递增。 */
static int aes_ctr_crypt(const uint8_t key[BLE_ENC_KEY_LEN], uint32_t seq, uint8_t dir,
                         const uint8_t *in, uint8_t *out, uint16_t len)
{
    mbedtls_aes_context aes;
    uint8_t nonce[16], stream[16];
    size_t nc_off = 0u;
    int ret;

    mbedtls_aes_init(&aes);
    ret = mbedtls_aes_setkey_enc(&aes, key, 128);
    if (ret == 0) {
        memset(nonce, 0, sizeof(nonce));
        nonce[0] = (uint8_t)(seq & 0xFFu);
        nonce[1] = (uint8_t)((seq >> 8) & 0xFFu);
        nonce[2] = (uint8_t)((seq >> 16) & 0xFFu);
        nonce[3] = (uint8_t)((seq >> 24) & 0xFFu);
        nonce[4] = dir;
        ret = mbedtls_aes_crypt_ctr(&aes, len, &nc_off, nonce, stream, in, out);
    }
    mbedtls_aes_free(&aes);
    return ret;
}
#endif /* SOCK_BLE_PSK_EN */

/*===========================================================================*/
/* 初始化/断连                                                                */
/*===========================================================================*/
void socket_proto_init(void)
{
#if SOCK_BLE_PSK_EN
    OS_MutexCreate(&s_enc_lock);
#endif
}

/* BLE 断连：销毁会话密钥/序号(§8.7)，握手状态复位。 */
void socket_proto_on_ble_disconnected(void)
{
    s_handshake_done = false;
#if SOCK_BLE_PSK_EN
    OS_MutexLock(&s_enc_lock, OS_WAIT_FOREVER);
    s_enc_active      = false;
    s_enc_pending     = false;
    s_rx_seq_valid    = false;
    s_tx_seq          = 0u;
    s_rx_seq_last     = 0u;
    memset(s_session_key, 0, sizeof(s_session_key));
    memset(s_nonce_app, 0, sizeof(s_nonce_app));
    memset(s_nonce_dev, 0, sizeof(s_nonce_dev));
    OS_MutexUnlock(&s_enc_lock);
#endif
    LOG(LOG_LVL_INFO, "[proto] ble disconnected, session cleared\r\n");
}

/* 组 0xA1(上行)帧并通过 TX Notify 发出。CRC 覆盖 帧头~Payload。
 * 加密会话中非白名单指令：LEN=4+密文长，Payload=[seq(4B LE 明文)][密文]。 */
static void ble_send_frame(uint8_t cmd, const uint8_t *payload, uint8_t payload_len)
{
    uint8_t buf[BLE_FRAME_BUF_MAX];
    uint16_t i = 0;

#if SOCK_BLE_PSK_EN
    {
        uint8_t  key[BLE_ENC_KEY_LEN];
        bool     enc;
        uint32_t seq;

        OS_MutexLock(&s_enc_lock, OS_WAIT_FOREVER);
        enc = s_enc_active && !ble_cmd_is_plaintext(cmd);
        if (enc) {
            seq = s_tx_seq++;
            memcpy(key, s_session_key, BLE_ENC_KEY_LEN);
        }
        OS_MutexUnlock(&s_enc_lock);

        if (enc) {
            if (payload_len > (uint8_t)(BLE_FRAME_BUF_MAX - 5u - 4u)) {
                payload_len = (uint8_t)(BLE_FRAME_BUF_MAX - 5u - 4u);
            }
            buf[i++] = PROTO_FRAME_HEADER_UP;
            buf[i++] = cmd;
            buf[i++] = (uint8_t)(payload_len + 4u);
            buf[i++] = (uint8_t)(seq & 0xFFu);
            buf[i++] = (uint8_t)((seq >> 8) & 0xFFu);
            buf[i++] = (uint8_t)((seq >> 16) & 0xFFu);
            buf[i++] = (uint8_t)((seq >> 24) & 0xFFu);
            if (payload && payload_len) {
                if (aes_ctr_crypt(key, seq, BLE_DIR_UP, payload, &buf[i], payload_len) != 0) {
                    LOG(LOG_LVL_ERROR, "[proto] enc send fail cmd 0x%02X\r\n", cmd);
                    return;
                }
                i += payload_len;
            }
            {
                uint16_t crc = protocol_crc16(buf, i);
                buf[i++] = (uint8_t)(crc & 0xFFu);
                buf[i++] = (uint8_t)(crc >> 8);
            }
            usr_ble_send(buf, (uint16_t)i);
            return;
        }
    }
#endif /* SOCK_BLE_PSK_EN */

    if (payload_len > (BLE_FRAME_BUF_MAX - 5u)) {
        payload_len = (uint8_t)(BLE_FRAME_BUF_MAX - 5u);
    }

    buf[i++] = PROTO_FRAME_HEADER_UP;   /* 0xA1 设备→手机 */
    buf[i++] = cmd;
    buf[i++] = payload_len;
    if (payload && payload_len) {
        memcpy(&buf[i], payload, payload_len);
        i += payload_len;
    }
    uint16_t crc = protocol_crc16(buf, i);
    buf[i++] = (uint8_t)(crc & 0xFFu);
    buf[i++] = (uint8_t)(crc >> 8);

    usr_ble_send(buf, (uint16_t)i);
}

#if SOCK_TM_LEGACY_EN
static void to_hex(char *out, size_t out_cap, const uint8_t *bin, uint8_t n)
{
    static const char hexdigit[] = "0123456789ABCDEF";
    size_t i;
    if (n > (out_cap - 1u) / 2u) {
        n = (uint8_t)((out_cap - 1u) / 2u);
    }
    for (i = 0; i < n; i++) {
        out[i * 2u]     = hexdigit[(bin[i] >> 4) & 0x0Fu];
        out[i * 2u + 1] = hexdigit[bin[i] & 0x0Fu];
    }
    out[i * 2u] = '\0';
}
#endif /* SOCK_TM_LEGACY_EN */

void socket_proto_send_response(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    ble_send_frame(cmd, payload, len);
}

/*===========================================================================*/
/* 指令分发(BLE -> 设备)                                                       */
/*===========================================================================*/
static void socket_proto_dispatch(uint8_t cmd, const uint8_t *payload, uint8_t payload_len)
{
    switch (cmd) {
    case CMD_SET_ALL_SW: {
        set_all_sw_t s;
        if (set_all_sw_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_switch(s.on_off != 0, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_CH1_SW: {
        set_ch1_sw_t s;
        if (set_ch1_sw_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_channel(1, s.on_off != 0, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_CH2_SW: {
        set_ch2_sw_t s;
        if (set_ch2_sw_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_channel(2, s.on_off != 0, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_COUNT_DOWN: {
#if SOCK_TIMER_COUNTDOWN_EN
        set_count_down_t s;
        if (set_count_down_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_countdown(&s, SOCK_SRC_BLE);
        }
#endif
        break;
    }
    case CMD_GET_COUNT_DOWN: {
#if SOCK_TIMER_COUNTDOWN_EN
        /* 返回倒计时剩余(进行中)或全 0(未设置/已结束)。布局同 set_count_down。 */
        set_count_down_t cd;
        socket_timer_get_countdown_remaining(&cd);
        uint8_t buf[8];
        uint8_t n = set_count_down_pack(&cd, buf);
        ble_send_frame(CMD_GET_COUNT_DOWN, buf, n);
#endif
        break;
    }
    case CMD_SET_CYCLE_TIMER: {
#if SOCK_TIMER_CYCLE_EN
        set_cycle_timer_t s;
        if (set_cycle_timer_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_cycle(&s, SOCK_SRC_BLE);
        }
#endif
        break;
    }
    case CMD_GET_CYCLE_TIMER: {
#if SOCK_TIMER_CYCLE_EN
        set_cycle_timer_t cur;
        uint8_t buf[10];
        socket_timer_get_cycle(&cur);
        ble_send_frame(CMD_GET_CYCLE_TIMER, buf, set_cycle_timer_pack(&cur, buf));
#endif
        break;
    }
    case CMD_SET_RANDOM_TIMER: {
#if SOCK_TIMER_RANDOM_EN
        set_random_timer_t s;
        if (set_random_timer_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_random(&s, SOCK_SRC_BLE);
        }
#endif
        break;
    }
    case CMD_GET_RANDOM_TIMER: {
#if SOCK_TIMER_RANDOM_EN
        set_random_timer_t cur;
        uint8_t buf[6];
        socket_timer_get_random(&cur);
        ble_send_frame(CMD_GET_RANDOM_TIMER, buf, set_random_timer_pack(&cur, buf));
#endif
        break;
    }
    case CMD_SET_INCHING_SW: {
#if SOCK_TIMER_INCHING_EN
        set_inching_sw_t s;
        if (set_inching_sw_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_inching(&s, SOCK_SRC_BLE);
        }
#endif
        break;
    }
    case CMD_GET_INCHING_SW: {
#if SOCK_TIMER_INCHING_EN
        set_inching_sw_t cur;
        uint8_t buf[3];
        socket_timer_get_inching(&cur);
        ble_send_frame(CMD_GET_INCHING_SW, buf, set_inching_sw_pack(&cur, buf));
#endif
        break;
    }
    case CMD_SET_POWER_UP_STATE: {
        set_power_up_state_t s;
        if (set_power_up_state_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_relay_status(s.mode, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_LED_INDICATOR: {
        set_led_indicator_t s;
        if (set_led_indicator_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_light_mode(s.mode, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_CHILD_LOCK: {
        set_child_lock_t s;
        if (set_child_lock_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_child_lock(s.on_off != 0, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_OVERCHARGE: {
        set_overcharge_t s;
        if (set_overcharge_unpack(payload, payload_len, &s) == 0) {
            socket_meter_set_overcharge(s.on_off != 0, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_SET_REMOTE_CTRL: {
        set_remote_ctrl_t s;
        if (set_remote_ctrl_unpack(payload, payload_len, &s) == 0) {
            socket_channel_set_remote(s.on_off != 0, SOCK_SRC_BLE);
        }
        break;
    }
    /* NOTIFY_* 是设备→手机方向；收到忽略(防误用)。 */
    case CMD_NOTIFY_CURR:
    case CMD_NOTIFY_VOL:
    case CMD_NOTIFY_PWR:
    case CMD_NOTIFY_ENERGY:
    case CMD_NOTIFY_FAULT:
        break;
    /* ---- 设备唯一标识查询(融合版 10.1)：type+id，SN 未烧录 → 返 MAC ---- */
    case CMD_GET_DEVICE_ID: {
        uint8_t buf[13];    /* type(1) + MAC hex(12) */
        uint8_t mac[6];
        uint8_t i;
        buf[0] = DEVICE_ID_TYPE_MAC;
        usr_app_wifi_mac_get(mac);
        for (i = 0u; i < 6u; i++) {
            static const char hexdigit[] = "0123456789ABCDEF";
            buf[1u + i * 2u]      = hexdigit[(mac[i] >> 4) & 0x0Fu];
            buf[1u + i * 2u + 1u] = hexdigit[mac[i] & 0x0Fu];
        }
        ble_send_frame(CMD_GET_DEVICE_ID, buf, sizeof(buf));
        break;
    }
    /* ---- 配网/状态查询类：转 socket_net_cfg(响应帧由其组发) ---- */
    case NETCFG_CMD_GET_DEVICE_IP:            /* 0x09 */
    case NETCFG_CMD_GET_WIFI_RSSI:            /* 0x0A(未握手亦放行，见 on_ble_rx 门禁) */
    case NETCFG_CMD_SET_BIND_STATE:           /* 0x0D */
    case NETCFG_CMD_RESET_DEVICE:             /* 0x0E */
    case NETCFG_CMD_UPDATE_AP_LIST:           /* 0x10 */
    case NETCFG_CMD_SET_WIFI_SSID:            /* 0x11 */
    case NETCFG_CMD_SET_WIFI_PASSWORD:        /* 0x12 */
    case NETCFG_CMD_GET_PROVISION_STATE:      /* 0x13 */
    case NETCFG_CMD_GET_WIFI_CONNECT_STATE:   /* 0x14 */
    case NETCFG_CMD_GET_MQTT_CONNECT_STATE:   /* 0x15 */
        socket_net_cfg_on_ble_cmd(cmd, payload, payload_len);
        break;
    default:
        /* ch3..ch8(0x23..0x28)：payload 同 on_off(1 字节)，ch1/ch2 已有显式分支。 */
        if ((cmd >= (uint8_t)(CMD_SET_CH1_SW + 2u)) && (cmd <= (uint8_t)(CMD_SET_CH1_SW + 7u))) {
            set_all_sw_t sw;
            if (set_all_sw_unpack(payload, payload_len, &sw) == 0) {
                uint8_t ch = (uint8_t)(cmd - CMD_SET_CH1_SW + 1u);
                socket_channel_set_channel(ch, sw.on_off != 0, SOCK_SRC_BLE);
            }
            break;
        }
        LOG(LOG_LVL_WARN, "[proto] unhandled cmd 0x%02X\r\n", cmd);
        break;
    }
    (void)payload;
}

void socket_proto_on_ble_rx(const uint8_t *data, uint16_t len)
{
    uint8_t cmd;
    const uint8_t *payload;
    uint8_t payload_len;
    int r;

    if ((data == NULL) || (len == 0u)) {
        return;
    }

    r = protocol_parse_frame(data, len, &cmd, &payload, &payload_len);
    if (r != 0) {
        LOG(LOG_LVL_WARN, "[proto] frame parse fail: %d\r\n", r);
        return;
    }

    /* 握手(两步挑战应答，协议第八节 8.3)：
     *   ① 0x00 "CCHIP"(5B)=明文模式 → 回 "CCHIP"+xx+yy(7B)；
     *      0x00 "CCHIP"+nonce_app(8B)(LEN=13)=加密模式 → 回 "CCHIP"+xx+yy+nonce_dev(15B)；
     *      响应模式由 APP 下发长度自适应(APP 按响应长度判别：7B=明文 / 15B=加密)。
     *   ② 0x01 "CCHIP"+(xx^0x24)+(yy^0x4C) → 校验通过回 "CCHIP"+0x00，此后放行其余
     *      指令；加密模式下此时双方派生 session_key(仅 0x00 阶段交换随机数)。 */
    if (cmd == CMD_SHAKE_BEGIN) {
        s_handshake_done = false;
        s_shake_xx = (uint8_t)OS_Rand32();
        s_shake_yy = (uint8_t)(OS_Rand32() >> 8);
#if SOCK_BLE_PSK_EN
        s_enc_active   = false;     /* 新握手作废旧会话(BLE 任务单点写) */
        s_enc_pending  = false;
        s_rx_seq_valid = false;
        if ((payload_len >= (5u + BLE_NONCE_LEN)) && (memcmp(payload, "CCHIP", 5u) == 0)) {
            uint8_t resp[5u + 2u + BLE_NONCE_LEN];
            uint32_t r0 = OS_Rand32();
            uint32_t r1 = OS_Rand32();
            memcpy(s_nonce_app, &payload[5], BLE_NONCE_LEN);
            memcpy(s_nonce_dev, &r0, 4u);
            memcpy(&s_nonce_dev[4], &r1, 4u);
            memcpy(resp, "CCHIP", 5u);
            resp[5] = s_shake_xx;
            resp[6] = s_shake_yy;
            memcpy(&resp[7], s_nonce_dev, BLE_NONCE_LEN);
            s_enc_pending = true;   /* 0x01 校验通过后派生 session_key */
            ble_send_frame(CMD_SHAKE_BEGIN, resp, sizeof(resp));
            LOG(LOG_LVL_INFO, "[proto] shake begin (enc), challenge %02X %02X\r\n",
                s_shake_xx, s_shake_yy);
            return;
        }
#endif
        {
            uint8_t resp[7] = {'C', 'C', 'H', 'I', 'P', s_shake_xx, s_shake_yy};
            ble_send_frame(CMD_SHAKE_BEGIN, resp, sizeof(resp));
        }
        LOG(LOG_LVL_INFO, "[proto] shake begin, challenge %02X %02X\r\n", s_shake_xx, s_shake_yy);
        return;
    }
    if (cmd == CMD_SHAKE_ACK) {
        uint8_t status = 0x01u;
        if ((payload_len >= 7u) && (memcmp(payload, "CCHIP", 5u) == 0) &&
            (payload[5] == (uint8_t)(s_shake_xx ^ 0x24u)) &&
            (payload[6] == (uint8_t)(s_shake_yy ^ 0x4Cu))) {
            s_handshake_done = true;
            status = 0x00u;
            LOG(LOG_LVL_INFO, "[proto] handshake ok\r\n");
#if SOCK_BLE_PSK_EN
            if (s_enc_pending) {
                s_enc_pending = false;
                OS_MutexLock(&s_enc_lock, OS_WAIT_FOREVER);
                if (derive_session_key() == 0) {
                    s_enc_active      = true;   /* 此后非白名单指令走加密帧 */
                    s_tx_seq          = 0u;
                    s_rx_seq_valid    = false;
                    LOG(LOG_LVL_INFO, "[proto] session key derived, enc mode on\r\n");
                } else {
                    LOG(LOG_LVL_ERROR, "[proto] session key derive fail\r\n");
                }
                OS_MutexUnlock(&s_enc_lock);
            }
#endif
            /* 协议约定：MQTT 已连时握手成功后主动上报连接状态(0x15)。 */
            socket_net_cfg_on_ble_cmd(NETCFG_CMD_GET_MQTT_CONNECT_STATE, NULL, 0u);
        } else {
            LOG(LOG_LVL_WARN, "[proto] handshake verify fail\r\n");
        }
        {
            uint8_t resp[6] = {'C', 'C', 'H', 'I', 'P', status};
            ble_send_frame(CMD_SHAKE_ACK, resp, sizeof(resp));
        }
        return;
    }

    if (!s_handshake_done && (cmd != NETCFG_CMD_GET_WIFI_RSSI)) {
        LOG(LOG_LVL_WARN, "[proto] reject cmd 0x%02X before handshake\r\n", cmd);
        return;
    }

#if SOCK_BLE_PSK_EN
    /* 加密会话中的非白名单指令：拆 [seq(4B)][密文] → AES-CTR 解密后分发。
     * 下行 seq 严格递增防重放(§11.2)。 */
    if (s_enc_active && !ble_cmd_is_plaintext(cmd)) {
        uint8_t  key[BLE_ENC_KEY_LEN];
        uint8_t  plain[BLE_RX_PLAIN_MAX];
        bool     active;
        uint32_t seq;
        uint16_t clen;

        OS_MutexLock(&s_enc_lock, OS_WAIT_FOREVER);
        active = s_enc_active;
        if (active) {
            memcpy(key, s_session_key, BLE_ENC_KEY_LEN);
        }
        OS_MutexUnlock(&s_enc_lock);
        if (!active) {
            socket_proto_dispatch(cmd, payload, payload_len);
            return;
        }

        if (payload_len < 4u) {
            LOG(LOG_LVL_WARN, "[proto] enc frame too short (cmd 0x%02X)\r\n", cmd);
            return;
        }
        seq = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
              ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
        if (s_rx_seq_valid && (seq <= s_rx_seq_last)) {
            LOG(LOG_LVL_WARN, "[proto] replay seq %u dropped (last %u)\r\n",
                (unsigned)seq, (unsigned)s_rx_seq_last);
            return;
        }
        clen = (uint16_t)(payload_len - 4u);
        if (clen > BLE_RX_PLAIN_MAX) {
            LOG(LOG_LVL_WARN, "[proto] enc payload %u > %u\r\n", (unsigned)clen, BLE_RX_PLAIN_MAX);
            return;
        }
        if (aes_ctr_crypt(key, seq, BLE_DIR_DOWN, &payload[4], plain, clen) != 0) {
            LOG(LOG_LVL_ERROR, "[proto] aes decrypt fail (cmd 0x%02X)\r\n", cmd);
            return;
        }
        s_rx_seq_last  = seq;
        s_rx_seq_valid = true;
        socket_proto_dispatch(cmd, plain, (uint8_t)clen);
        return;
    }
#endif /* SOCK_BLE_PSK_EN */

    socket_proto_dispatch(cmd, payload, payload_len);
}

/*===========================================================================*/
/* 设备→手机 通知                                                              */
/*===========================================================================*/
void socket_proto_notify_switch(bool on)
{
    set_all_sw_t s;
    uint8_t buf[4];
    s.on_off = on ? 1u : 0u;
    ble_send_frame(CMD_SET_ALL_SW, buf, set_all_sw_pack(&s, buf));
}

void socket_proto_notify_channel(uint8_t ch, bool on)
{
    /* BLE 通道指令 0x21..0x28 对应 ch1..ch8；越界忽略。 */
    if ((ch == 0u) || (ch > 8u)) {
        return;
    }
    uint8_t v   = on ? 1u : 0u;
    uint8_t cmd = (uint8_t)(CMD_SET_CH1_SW + (ch - 1u));
    ble_send_frame(cmd, &v, 1u);
}

void socket_proto_notify_meter(uint16_t cur, uint16_t vol, uint16_t pwr, uint16_t eng)
{
    uint8_t b[2];
    notify_curr_t   c = { .value = cur };
    notify_vol_t    v = { .value = vol };
    notify_pwr_t    p = { .value = pwr };
    notify_energy_t e = { .value = eng };
    ble_send_frame(CMD_NOTIFY_CURR,   b, notify_curr_pack(&c, b));
    ble_send_frame(CMD_NOTIFY_VOL,    b, notify_vol_pack(&v, b));
    ble_send_frame(CMD_NOTIFY_PWR,    b, notify_pwr_pack(&p, b));
    ble_send_frame(CMD_NOTIFY_ENERGY, b, notify_energy_pack(&e, b));
}

void socket_proto_notify_fault(uint8_t code)
{
    notify_fault_t f = { .fault_code = code };
    uint8_t b;
    ble_send_frame(CMD_NOTIFY_FAULT, &b, notify_fault_pack(&f, &b));
}

/*===========================================================================*/
/* 定时参数 hex 编码(旧物模型 string 属性方案A，SOCK_TM_LEGACY_EN 时编译)       */
/*===========================================================================*/
#if SOCK_TM_LEGACY_EN
const char *socket_proto_cycle_to_hex(void)
{
    static char hex[32];
    set_cycle_timer_t c;
    uint8_t buf[10];
    socket_timer_get_cycle(&c);
    to_hex(hex, sizeof(hex), buf, set_cycle_timer_pack(&c, buf));
    return hex;
}

const char *socket_proto_random_to_hex(void)
{
    static char hex[16];
    set_random_timer_t r;
    uint8_t buf[6];
    socket_timer_get_random(&r);
    to_hex(hex, sizeof(hex), buf, set_random_timer_pack(&r, buf));
    return hex;
}

const char *socket_proto_inching_to_hex(void)
{
    static char hex[16];
    set_inching_sw_t i;
    uint8_t buf[3];
    socket_timer_get_inching(&i);
    to_hex(hex, sizeof(hex), buf, set_inching_sw_pack(&i, buf));
    return hex;
}
#endif /* SOCK_TM_LEGACY_EN */

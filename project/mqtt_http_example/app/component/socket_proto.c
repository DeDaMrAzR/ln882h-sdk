/**
 * @file socket_proto.c
 * @brief BLE 协议胶水实现：握手、帧解析分发、设备→手机通知、定时参数 hex 编码。
 */

#include "socket_proto.h"
#include "protocol_gen.h"
#include "socket_channel.h"
#include "socket_meter.h"
#include "socket_timer.h"

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>
#include <stdio.h>

#define BLE_FRAME_BUF_MAX   64u

static bool s_handshake_done = false;

/* 组 0xA1(上行)帧并通过 TX Notify 发出。CRC 覆盖 帧头~Payload。 */
static void ble_send_frame(uint8_t cmd, const uint8_t *payload, uint8_t payload_len)
{
    uint8_t buf[BLE_FRAME_BUF_MAX];
    uint16_t i = 0;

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
        set_count_down_t s;
        if (set_count_down_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_countdown(&s, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_GET_COUNT_DOWN: {
        /* 返回倒计时剩余(进行中)或全 0(未设置/已结束)。布局同 set_count_down。 */
        set_count_down_t cd;
        socket_timer_get_countdown_remaining(&cd);
        uint8_t buf[8];
        uint8_t n = set_count_down_pack(&cd, buf);
        ble_send_frame(CMD_GET_COUNT_DOWN, buf, n);
        break;
    }
    case CMD_SET_CYCLE_TIMER: {
        set_cycle_timer_t s;
        if (set_cycle_timer_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_cycle(&s, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_GET_CYCLE_TIMER: {
        set_cycle_timer_t cur;
        uint8_t buf[10];
        socket_timer_get_cycle(&cur);
        ble_send_frame(CMD_GET_CYCLE_TIMER, buf, set_cycle_timer_pack(&cur, buf));
        break;
    }
    case CMD_SET_RANDOM_TIMER: {
        set_random_timer_t s;
        if (set_random_timer_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_random(&s, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_GET_RANDOM_TIMER: {
        set_random_timer_t cur;
        uint8_t buf[6];
        socket_timer_get_random(&cur);
        ble_send_frame(CMD_GET_RANDOM_TIMER, buf, set_random_timer_pack(&cur, buf));
        break;
    }
    case CMD_SET_INCHING_SW: {
        set_inching_sw_t s;
        if (set_inching_sw_unpack(payload, payload_len, &s) == 0) {
            socket_timer_set_inching(&s, SOCK_SRC_BLE);
        }
        break;
    }
    case CMD_GET_INCHING_SW: {
        set_inching_sw_t cur;
        uint8_t buf[3];
        socket_timer_get_inching(&cur);
        ble_send_frame(CMD_GET_INCHING_SW, buf, set_inching_sw_pack(&cur, buf));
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

    /* 握手 0x00/0x01：连接后必须先握手，否则除 0x0A 外指令被拒。 */
    if (cmd == CMD_SHAKE_BEGIN) {
        uint8_t a = (payload_len >= 1u) ? payload[0] : 0u;
        uint8_t b = (payload_len >= 2u) ? payload[1] : 0u;
        uint8_t resp[2] = {(uint8_t)(a ^ 0x24u), (uint8_t)(b ^ 0x4Cu)};
        s_handshake_done = true;
        ble_send_frame(CMD_SHAKE_ACK, resp, 2u);
        LOG(LOG_LVL_INFO, "[proto] handshake ok\r\n");
        return;
    }
    if (cmd == CMD_SHAKE_ACK) {
        s_handshake_done = true;
        return;
    }

    if (!s_handshake_done && (cmd != 0x0Au)) {
        LOG(LOG_LVL_WARN, "[proto] reject cmd 0x%02X before handshake\r\n", cmd);
        return;
    }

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
/* 定时参数 hex 编码(MQTT string 属性方案A)                                   */
/*===========================================================================*/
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

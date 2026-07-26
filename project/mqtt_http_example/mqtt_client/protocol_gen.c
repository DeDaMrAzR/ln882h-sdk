/* 自动生成，请勿手工编辑。由 gen_protocol.py 从 协议schema.yaml 生成。 */
#include "protocol_gen.h"
#include <string.h>

/* Modbus CRC-16: poly=0xA001, init=0xFFFF, 小端序 */
uint16_t protocol_crc16(const uint8_t *pbuff, uint32_t len) {
    uint16_t crc = 0xFFFF;
    uint16_t poly[2] = {0x0000, 0xA001};
    for (uint32_t j = len; j > 0; j--) {
        uint8_t ds = *pbuff++;
        for (int i = 0; i < 8; i++) {
            crc = (crc >> 1) ^ poly[(crc ^ ds) & 1];
            ds >>= 1;
        }
    }
    return crc;
}

/* 组帧: [0xA0][cmd][len][payload][crc_lo][crc_hi]，返回总长 */
uint16_t protocol_build_frame(uint8_t cmd, const uint8_t *payload, uint8_t payload_len, uint8_t *out) {
    uint16_t i = 0;
    out[i++] = PROTO_FRAME_HEADER_DOWN;
    out[i++] = cmd;
    out[i++] = payload_len;
    if (payload_len && payload) memcpy(&out[i], payload, payload_len);
    i += payload_len;
    uint16_t crc = protocol_crc16(out, i);
    out[i++] = (uint8_t)(crc & 0xFF);
    out[i++] = (uint8_t)(crc >> 8);
    return i;
}

/* 拆帧: 校验帧头+CRC，输出 cmd / payload / payload_len。0=成功，<0=错误 */
int protocol_parse_frame(const uint8_t *frame, uint16_t frame_len, uint8_t *cmd, const uint8_t **payload, uint8_t *payload_len) {
    if (frame_len < 5) return -1;
    if (frame[0] != PROTO_FRAME_HEADER_DOWN && frame[0] != PROTO_FRAME_HEADER_UP) return -2;
    uint8_t plen = frame[2];
    if (frame_len != (uint16_t)(3 + plen + 2)) return -3;
    uint16_t calc = protocol_crc16(frame, 3 + plen);
    uint16_t got  = (uint16_t)frame[3 + plen] | ((uint16_t)frame[3 + plen + 1] << 8);
    if (calc != got) return -4;
    *cmd = frame[1];
    *payload = frame + 3;
    *payload_len = plen;
    return 0;
}

uint8_t set_all_sw_pack(const set_all_sw_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->on_off;
    return (uint8_t)(o - out);
}

int set_all_sw_unpack(const uint8_t *in, uint8_t len, set_all_sw_t *p) {
    if (len < 1) return -1;
    p->on_off = *in++;
    return 0;
}

uint8_t set_ch1_sw_pack(const set_ch1_sw_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->on_off;
    return (uint8_t)(o - out);
}

int set_ch1_sw_unpack(const uint8_t *in, uint8_t len, set_ch1_sw_t *p) {
    if (len < 1) return -1;
    p->on_off = *in++;
    return 0;
}

uint8_t set_ch2_sw_pack(const set_ch2_sw_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->on_off;
    return (uint8_t)(o - out);
}

int set_ch2_sw_unpack(const uint8_t *in, uint8_t len, set_ch2_sw_t *p) {
    if (len < 1) return -1;
    p->on_off = *in++;
    return 0;
}

uint8_t set_count_down_pack(const set_count_down_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = p->action;
    *o++ = p->hours;
    *o++ = p->minutes;
    *o++ = p->seconds;
    return (uint8_t)(o - out);
}

int set_count_down_unpack(const uint8_t *in, uint8_t len, set_count_down_t *p) {
    if (len < 5) return -1;
    p->channel_enable = *in++;
    p->action = *in++;
    p->hours = *in++;
    p->minutes = *in++;
    p->seconds = *in++;
    return 0;
}

uint8_t get_count_down_pack(const get_count_down_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = p->action;
    *o++ = p->hours;
    *o++ = p->minutes;
    *o++ = p->seconds;
    return (uint8_t)(o - out);
}

int get_count_down_unpack(const uint8_t *in, uint8_t len, get_count_down_t *p) {
    if (len < 5) return -1;
    p->channel_enable = *in++;
    p->action = *in++;
    p->hours = *in++;
    p->minutes = *in++;
    p->seconds = *in++;
    return 0;
}

uint8_t set_cycle_timer_pack(const set_cycle_timer_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = p->week;
    *o++ = (uint8_t)(p->start_time & 0xFF);
    *o++ = (uint8_t)(p->start_time >> 8);
    *o++ = (uint8_t)(p->end_time & 0xFF);
    *o++ = (uint8_t)(p->end_time >> 8);
    *o++ = (uint8_t)(p->on_time & 0xFF);
    *o++ = (uint8_t)(p->on_time >> 8);
    *o++ = (uint8_t)(p->off_time & 0xFF);
    *o++ = (uint8_t)(p->off_time >> 8);
    return (uint8_t)(o - out);
}

int set_cycle_timer_unpack(const uint8_t *in, uint8_t len, set_cycle_timer_t *p) {
    if (len < 10) return -1;
    p->channel_enable = *in++;
    p->week = *in++;
    p->start_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->end_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->on_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->off_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t get_cycle_timer_pack(const get_cycle_timer_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = p->week;
    *o++ = (uint8_t)(p->start_time & 0xFF);
    *o++ = (uint8_t)(p->start_time >> 8);
    *o++ = (uint8_t)(p->end_time & 0xFF);
    *o++ = (uint8_t)(p->end_time >> 8);
    *o++ = (uint8_t)(p->on_time & 0xFF);
    *o++ = (uint8_t)(p->on_time >> 8);
    *o++ = (uint8_t)(p->off_time & 0xFF);
    *o++ = (uint8_t)(p->off_time >> 8);
    return (uint8_t)(o - out);
}

int get_cycle_timer_unpack(const uint8_t *in, uint8_t len, get_cycle_timer_t *p) {
    if (len < 10) return -1;
    p->channel_enable = *in++;
    p->week = *in++;
    p->start_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->end_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->on_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->off_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t set_random_timer_pack(const set_random_timer_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = p->week;
    *o++ = (uint8_t)(p->start_time & 0xFF);
    *o++ = (uint8_t)(p->start_time >> 8);
    *o++ = (uint8_t)(p->end_time & 0xFF);
    *o++ = (uint8_t)(p->end_time >> 8);
    return (uint8_t)(o - out);
}

int set_random_timer_unpack(const uint8_t *in, uint8_t len, set_random_timer_t *p) {
    if (len < 6) return -1;
    p->channel_enable = *in++;
    p->week = *in++;
    p->start_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->end_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t get_random_timer_pack(const get_random_timer_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = p->week;
    *o++ = (uint8_t)(p->start_time & 0xFF);
    *o++ = (uint8_t)(p->start_time >> 8);
    *o++ = (uint8_t)(p->end_time & 0xFF);
    *o++ = (uint8_t)(p->end_time >> 8);
    return (uint8_t)(o - out);
}

int get_random_timer_unpack(const uint8_t *in, uint8_t len, get_random_timer_t *p) {
    if (len < 6) return -1;
    p->channel_enable = *in++;
    p->week = *in++;
    p->start_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    p->end_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t set_inching_sw_pack(const set_inching_sw_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = (uint8_t)(p->inch_time & 0xFF);
    *o++ = (uint8_t)(p->inch_time >> 8);
    return (uint8_t)(o - out);
}

int set_inching_sw_unpack(const uint8_t *in, uint8_t len, set_inching_sw_t *p) {
    if (len < 3) return -1;
    p->channel_enable = *in++;
    p->inch_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t get_inching_sw_pack(const get_inching_sw_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->channel_enable;
    *o++ = (uint8_t)(p->inch_time & 0xFF);
    *o++ = (uint8_t)(p->inch_time >> 8);
    return (uint8_t)(o - out);
}

int get_inching_sw_unpack(const uint8_t *in, uint8_t len, get_inching_sw_t *p) {
    if (len < 3) return -1;
    p->channel_enable = *in++;
    p->inch_time = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t notify_curr_pack(const notify_curr_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = (uint8_t)(p->value & 0xFF);
    *o++ = (uint8_t)(p->value >> 8);
    return (uint8_t)(o - out);
}

int notify_curr_unpack(const uint8_t *in, uint8_t len, notify_curr_t *p) {
    if (len < 2) return -1;
    p->value = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t notify_vol_pack(const notify_vol_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = (uint8_t)(p->value & 0xFF);
    *o++ = (uint8_t)(p->value >> 8);
    return (uint8_t)(o - out);
}

int notify_vol_unpack(const uint8_t *in, uint8_t len, notify_vol_t *p) {
    if (len < 2) return -1;
    p->value = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t notify_pwr_pack(const notify_pwr_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = (uint8_t)(p->value & 0xFF);
    *o++ = (uint8_t)(p->value >> 8);
    return (uint8_t)(o - out);
}

int notify_pwr_unpack(const uint8_t *in, uint8_t len, notify_pwr_t *p) {
    if (len < 2) return -1;
    p->value = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t notify_energy_pack(const notify_energy_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = (uint8_t)(p->value & 0xFF);
    *o++ = (uint8_t)(p->value >> 8);
    return (uint8_t)(o - out);
}

int notify_energy_unpack(const uint8_t *in, uint8_t len, notify_energy_t *p) {
    if (len < 2) return -1;
    p->value = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;
    return 0;
}

uint8_t set_power_up_state_pack(const set_power_up_state_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->mode;
    return (uint8_t)(o - out);
}

int set_power_up_state_unpack(const uint8_t *in, uint8_t len, set_power_up_state_t *p) {
    if (len < 1) return -1;
    p->mode = *in++;
    return 0;
}

uint8_t set_led_indicator_pack(const set_led_indicator_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->mode;
    return (uint8_t)(o - out);
}

int set_led_indicator_unpack(const uint8_t *in, uint8_t len, set_led_indicator_t *p) {
    if (len < 1) return -1;
    p->mode = *in++;
    return 0;
}

uint8_t set_child_lock_pack(const set_child_lock_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->on_off;
    return (uint8_t)(o - out);
}

int set_child_lock_unpack(const uint8_t *in, uint8_t len, set_child_lock_t *p) {
    if (len < 1) return -1;
    p->on_off = *in++;
    return 0;
}

uint8_t set_overcharge_pack(const set_overcharge_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->on_off;
    return (uint8_t)(o - out);
}

int set_overcharge_unpack(const uint8_t *in, uint8_t len, set_overcharge_t *p) {
    if (len < 1) return -1;
    p->on_off = *in++;
    return 0;
}

uint8_t set_remote_ctrl_pack(const set_remote_ctrl_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->on_off;
    return (uint8_t)(o - out);
}

int set_remote_ctrl_unpack(const uint8_t *in, uint8_t len, set_remote_ctrl_t *p) {
    if (len < 1) return -1;
    p->on_off = *in++;
    return 0;
}

uint8_t notify_fault_pack(const notify_fault_t *p, uint8_t *out) {
    uint8_t *o = out;
    *o++ = p->fault_code;
    return (uint8_t)(o - out);
}

int notify_fault_unpack(const uint8_t *in, uint8_t len, notify_fault_t *p) {
    if (len < 1) return -1;
    p->fault_code = *in++;
    return 0;
}

/* 分发：校验帧后按 cmd 调用对应 unpack；应用逻辑在此 TODO 处实现 */
int protocol_dispatch(const uint8_t *frame, uint16_t frame_len) {
    uint8_t cmd; const uint8_t *payload; uint8_t payload_len;
    int r = protocol_parse_frame(frame, frame_len, &cmd, &payload, &payload_len);
    if (r != 0) return r;
    switch (cmd) {
    case CMD_SET_ALL_SW: {
        set_all_sw_t s;
        if (set_all_sw_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_CH1_SW: {
        set_ch1_sw_t s;
        if (set_ch1_sw_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_CH2_SW: {
        set_ch2_sw_t s;
        if (set_ch2_sw_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_COUNT_DOWN: {
        set_count_down_t s;
        if (set_count_down_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_GET_COUNT_DOWN: {
        get_count_down_t s;
        if (get_count_down_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_CYCLE_TIMER: {
        set_cycle_timer_t s;
        if (set_cycle_timer_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_GET_CYCLE_TIMER: {
        get_cycle_timer_t s;
        if (get_cycle_timer_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_RANDOM_TIMER: {
        set_random_timer_t s;
        if (set_random_timer_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_GET_RANDOM_TIMER: {
        get_random_timer_t s;
        if (get_random_timer_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_INCHING_SW: {
        set_inching_sw_t s;
        if (set_inching_sw_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_GET_INCHING_SW: {
        get_inching_sw_t s;
        if (get_inching_sw_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_NOTIFY_CURR: {
        notify_curr_t s;
        if (notify_curr_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_NOTIFY_VOL: {
        notify_vol_t s;
        if (notify_vol_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_NOTIFY_PWR: {
        notify_pwr_t s;
        if (notify_pwr_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_NOTIFY_ENERGY: {
        notify_energy_t s;
        if (notify_energy_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_POWER_UP_STATE: {
        set_power_up_state_t s;
        if (set_power_up_state_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_LED_INDICATOR: {
        set_led_indicator_t s;
        if (set_led_indicator_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_CHILD_LOCK: {
        set_child_lock_t s;
        if (set_child_lock_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_OVERCHARGE: {
        set_overcharge_t s;
        if (set_overcharge_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_SET_REMOTE_CTRL: {
        set_remote_ctrl_t s;
        if (set_remote_ctrl_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    case CMD_NOTIFY_FAULT: {
        notify_fault_t s;
        if (notify_fault_unpack(payload, payload_len, &s) == 0) {
            (void)s; /* TODO: 应用层处理 */
        }
        break;
    }
    default:
        break;  /* 未知/手工指令（握手、配网等），另行处理 */
    }
    return 0;
}

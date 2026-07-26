/* 自动生成，请勿手工编辑。由 gen_protocol.py 从 协议schema.yaml 生成。 */
#ifndef __PROTOCOL_GEN_H__
#define __PROTOCOL_GEN_H__
#include <stdint.h>

/* ===== 帧常量 ===== */
#define PROTO_FRAME_HEADER_DOWN 0xA0
#define PROTO_FRAME_HEADER_UP   0xA1

/* ===== CMD 宏 ===== */
#define CMD_SHAKE_BEGIN            0x00
#define CMD_SHAKE_ACK              0x01
#define CMD_SET_ALL_SW             0x20
#define CMD_SET_CH1_SW             0x21
#define CMD_SET_CH2_SW             0x22
#define CMD_SET_COUNT_DOWN         0x30
#define CMD_GET_COUNT_DOWN         0x31
#define CMD_SET_CYCLE_TIMER        0x32
#define CMD_GET_CYCLE_TIMER        0x33
#define CMD_SET_RANDOM_TIMER       0x34
#define CMD_GET_RANDOM_TIMER       0x35
#define CMD_SET_INCHING_SW         0x36
#define CMD_GET_INCHING_SW         0x37
#define CMD_NOTIFY_CURR            0x40
#define CMD_NOTIFY_VOL             0x41
#define CMD_NOTIFY_PWR             0x42
#define CMD_NOTIFY_ENERGY          0x43
#define CMD_SET_POWER_UP_STATE     0x50
#define CMD_SET_LED_INDICATOR      0x52
#define CMD_SET_CHILD_LOCK         0x54
#define CMD_SET_OVERCHARGE         0x56
#define CMD_SET_REMOTE_CTRL        0x58
#define CMD_NOTIFY_FAULT           0x5A

/* ===== payload 结构体 ===== */
typedef struct {
    uint8_t    on_off;
} set_all_sw_t;

typedef struct {
    uint8_t    on_off;
} set_ch1_sw_t;

typedef struct {
    uint8_t    on_off;
} set_ch2_sw_t;

typedef struct {
    uint8_t    channel_enable;
    uint8_t    action;
    uint8_t    hours;
    uint8_t    minutes;
    uint8_t    seconds;
} set_count_down_t;

typedef struct {
    uint8_t    channel_enable;
    uint8_t    action;
    uint8_t    hours;
    uint8_t    minutes;
    uint8_t    seconds;
} get_count_down_t;

typedef struct {
    uint8_t    channel_enable;
    uint8_t    week;
    uint16_t   start_time;
    uint16_t   end_time;
    uint16_t   on_time;
    uint16_t   off_time;
} set_cycle_timer_t;

typedef struct {
    uint8_t    channel_enable;
    uint8_t    week;
    uint16_t   start_time;
    uint16_t   end_time;
    uint16_t   on_time;
    uint16_t   off_time;
} get_cycle_timer_t;

typedef struct {
    uint8_t    channel_enable;
    uint8_t    week;
    uint16_t   start_time;
    uint16_t   end_time;
} set_random_timer_t;

typedef struct {
    uint8_t    channel_enable;
    uint8_t    week;
    uint16_t   start_time;
    uint16_t   end_time;
} get_random_timer_t;

typedef struct {
    uint8_t    channel_enable;
    uint16_t   inch_time;
} set_inching_sw_t;

typedef struct {
    uint8_t    channel_enable;
    uint16_t   inch_time;
} get_inching_sw_t;

typedef struct {
    uint16_t   value;
} notify_curr_t;

typedef struct {
    uint16_t   value;
} notify_vol_t;

typedef struct {
    uint16_t   value;
} notify_pwr_t;

typedef struct {
    uint16_t   value;
} notify_energy_t;

typedef struct {
    uint8_t    mode;
} set_power_up_state_t;

typedef struct {
    uint8_t    mode;
} set_led_indicator_t;

typedef struct {
    uint8_t    on_off;
} set_child_lock_t;

typedef struct {
    uint8_t    on_off;
} set_overcharge_t;

typedef struct {
    uint8_t    on_off;
} set_remote_ctrl_t;

typedef struct {
    uint8_t    fault_code;
} notify_fault_t;

/* ===== 通用帧处理 ===== */
uint16_t protocol_crc16(const uint8_t *buf, uint32_t len);
uint16_t protocol_build_frame(uint8_t cmd, const uint8_t *payload, uint8_t payload_len, uint8_t *out);
int      protocol_parse_frame(const uint8_t *frame, uint16_t frame_len, uint8_t *cmd, const uint8_t **payload, uint8_t *payload_len);
int      protocol_dispatch(const uint8_t *frame, uint16_t frame_len);

/* ===== 各指令 pack/unpack ===== */
uint8_t set_all_sw_pack(const set_all_sw_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_all_sw_unpack(const uint8_t *in, uint8_t len, set_all_sw_t *p);  /* 0=ok, -1=过短 */
uint8_t set_ch1_sw_pack(const set_ch1_sw_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_ch1_sw_unpack(const uint8_t *in, uint8_t len, set_ch1_sw_t *p);  /* 0=ok, -1=过短 */
uint8_t set_ch2_sw_pack(const set_ch2_sw_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_ch2_sw_unpack(const uint8_t *in, uint8_t len, set_ch2_sw_t *p);  /* 0=ok, -1=过短 */
uint8_t set_count_down_pack(const set_count_down_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_count_down_unpack(const uint8_t *in, uint8_t len, set_count_down_t *p);  /* 0=ok, -1=过短 */
uint8_t get_count_down_pack(const get_count_down_t *p, uint8_t *out);   /* -> 写入字节数 */
int     get_count_down_unpack(const uint8_t *in, uint8_t len, get_count_down_t *p);  /* 0=ok, -1=过短 */
uint8_t set_cycle_timer_pack(const set_cycle_timer_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_cycle_timer_unpack(const uint8_t *in, uint8_t len, set_cycle_timer_t *p);  /* 0=ok, -1=过短 */
uint8_t get_cycle_timer_pack(const get_cycle_timer_t *p, uint8_t *out);   /* -> 写入字节数 */
int     get_cycle_timer_unpack(const uint8_t *in, uint8_t len, get_cycle_timer_t *p);  /* 0=ok, -1=过短 */
uint8_t set_random_timer_pack(const set_random_timer_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_random_timer_unpack(const uint8_t *in, uint8_t len, set_random_timer_t *p);  /* 0=ok, -1=过短 */
uint8_t get_random_timer_pack(const get_random_timer_t *p, uint8_t *out);   /* -> 写入字节数 */
int     get_random_timer_unpack(const uint8_t *in, uint8_t len, get_random_timer_t *p);  /* 0=ok, -1=过短 */
uint8_t set_inching_sw_pack(const set_inching_sw_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_inching_sw_unpack(const uint8_t *in, uint8_t len, set_inching_sw_t *p);  /* 0=ok, -1=过短 */
uint8_t get_inching_sw_pack(const get_inching_sw_t *p, uint8_t *out);   /* -> 写入字节数 */
int     get_inching_sw_unpack(const uint8_t *in, uint8_t len, get_inching_sw_t *p);  /* 0=ok, -1=过短 */
uint8_t notify_curr_pack(const notify_curr_t *p, uint8_t *out);   /* -> 写入字节数 */
int     notify_curr_unpack(const uint8_t *in, uint8_t len, notify_curr_t *p);  /* 0=ok, -1=过短 */
uint8_t notify_vol_pack(const notify_vol_t *p, uint8_t *out);   /* -> 写入字节数 */
int     notify_vol_unpack(const uint8_t *in, uint8_t len, notify_vol_t *p);  /* 0=ok, -1=过短 */
uint8_t notify_pwr_pack(const notify_pwr_t *p, uint8_t *out);   /* -> 写入字节数 */
int     notify_pwr_unpack(const uint8_t *in, uint8_t len, notify_pwr_t *p);  /* 0=ok, -1=过短 */
uint8_t notify_energy_pack(const notify_energy_t *p, uint8_t *out);   /* -> 写入字节数 */
int     notify_energy_unpack(const uint8_t *in, uint8_t len, notify_energy_t *p);  /* 0=ok, -1=过短 */
uint8_t set_power_up_state_pack(const set_power_up_state_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_power_up_state_unpack(const uint8_t *in, uint8_t len, set_power_up_state_t *p);  /* 0=ok, -1=过短 */
uint8_t set_led_indicator_pack(const set_led_indicator_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_led_indicator_unpack(const uint8_t *in, uint8_t len, set_led_indicator_t *p);  /* 0=ok, -1=过短 */
uint8_t set_child_lock_pack(const set_child_lock_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_child_lock_unpack(const uint8_t *in, uint8_t len, set_child_lock_t *p);  /* 0=ok, -1=过短 */
uint8_t set_overcharge_pack(const set_overcharge_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_overcharge_unpack(const uint8_t *in, uint8_t len, set_overcharge_t *p);  /* 0=ok, -1=过短 */
uint8_t set_remote_ctrl_pack(const set_remote_ctrl_t *p, uint8_t *out);   /* -> 写入字节数 */
int     set_remote_ctrl_unpack(const uint8_t *in, uint8_t len, set_remote_ctrl_t *p);  /* 0=ok, -1=过短 */
uint8_t notify_fault_pack(const notify_fault_t *p, uint8_t *out);   /* -> 写入字节数 */
int     notify_fault_unpack(const uint8_t *in, uint8_t len, notify_fault_t *p);  /* 0=ok, -1=过短 */

/* CMD_SHAKE_BEGIN (0x00): 含 const/transform 字段，需手工处理（如握手） */
/* CMD_SHAKE_ACK (0x01): 含 const/transform 字段，需手工处理（如握手） */

#endif /* __PROTOCOL_GEN_H__ */

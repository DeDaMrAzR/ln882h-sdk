/**
 * @file socket_dev.c
 * @brief 插座设备状态模型 + 业务逻辑实现。
 */

#include "socket_dev.h"
#include "socket_hal.h"
#include "socket_param.h"       /* 参数持久化(同步/防抖异步)，不再直接用 ln_kv */
#include "socket_energy.h"      /* 电量累计 专用存储(append 日志，不走 KV) */
#include "socket_clock.h"
#include "socket_proto.h"       /* BLE 通知 */
#include "onenet.h"             /* OneJSON: tm_post_property 等 */
#include "usr_onenet_tm_user.h" /* tm_prop_*_notify (MQTT 上报) */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

/* 过充保护(基础软件版)：功率低于阈值且持续超过此时长 → 自动断开。 */
#define OVERCHARGE_POWER_THR_W       (2.0f)
#define OVERCHARGE_DURATION_MS       (60u * 1000u)

/* 计量上报策略(7.5)：周期上报 + 变化量触发(取先到者)；变化量触发有最小间隔地板。 */
#define METER_NOTIFY_PERIOD_MS       (5u * 1000u)    /* 周期上报 */
#define METER_REPORT_MIN_MS          (1u * 1000u)    /* 变化量触发最小间隔 */
#define METER_REPORT_PWR_DELTA_W     (2.0f)          /* 功率绝对变化阈值 */
#define METER_REPORT_PWR_DELTA_PCT   (0.10f)         /* 功率相对变化阈值 10% */

/* 总控防浪涌(7.3)：开关 ON 时分通道错峰上电，避免多路同时合闸的瞬时大电流。
 * 关闭时两路同步断开(无浪涌)。仅作用于"总开关"。 */
#define SWITCH_STAGGER_DELAY_MS      (300u)          /* ch0 合闸后多久再合 ch1 */

/* 故障保护(7.9)：阈值 + 持续去抖。模拟计量值(220V/~0.5A/~100W)不会误触发；
 * 真实硬件接入后按校准/规格调整阈值即可生效。 */
#define FAULT_DEBOUNCE_MS            (3u * 1000u)    /* 越限持续此时长才告警 */
#define FAULT_OV_CURR_A             (16.0f)         /* 过流 */
#define FAULT_OV_VOL_V              (264.0f)        /* 过压 */
#define FAULT_OV_PWR_W              (3680.0f)       /* 过载 */
#define FAULT_LS_VOL_V              (140.0f)        /* 欠压 */
/* 注：物模型 fault enum {0:ov_curr,1:ov_vol,2:ov_pwr,3:ls_vol} 未定义"正常"值，
 *      故 firmware 采用"锁定告警"语义——越限达去抖时长即锁定并一次性事件上报，重启前不清。
 *      "正常"由"无 NOTIFY_FAULT 事件"隐含表达。 */
#define RANDOM_TOGGLE_PROB          (5u)            /* 每分钟 1/5 概率评估翻转 */
#define RANDOM_MIN_DWELL_MIN        (5u)            /* 两次翻转最小间隔(分钟) */

/* 频繁操作(继电器/配置)：防抖落盘，默认停止 3s 后再写一次(减少 flash 写磨损)。
 * 低频/一次性写入(定时参数、电量周期存盘)用 param_set_blob 同步写。 */
#define save_u8_debounced(k, v)      param_set_u8_later((k), (v), PARAM_DEFAULT_DEBOUNCE_MS)

typedef struct {
    /* 开关 */
    bool ch[2];                 /* ch1=idx0, ch2=idx1 */
    /* 计量 */
    float voltage;
    float current;
    float power;
    /* 电量累计由 socket_energy 模块独立管理(append 日志，不走 KV) */
    /* 定时 */
    set_count_down_t  countdown;
    bool              countdown_active;
    uint32_t          countdown_end_ms;
    set_cycle_timer_t cycle;
    bool              cycle_set;
    bool              cycle_last_on;
    set_random_timer_t random;
    bool              random_set;
    bool              random_last_on;
    bool              random_last_in_window;
    uint16_t          random_last_toggle_min;
    uint32_t          rng_seed;
    uint16_t          timer_last_min;
    set_inching_sw_t  inching;
    bool              inching_set;
    /* 配置 */
    uint8_t relay_status;       /* 0=记忆 1=开 2=关 */
    uint8_t light_mode;
    uint8_t child_lock;
    uint8_t overcharge_enable;
    uint8_t remote_enable;
    uint8_t fault;             /* 当前/最近告警码 0..3(物模型 enum) */
    bool    fault_latched;     /* 已锁定告警(上升沿只报一次，重启前不清) */
    /* 连接 */
    bool ble_connected;
    bool mqtt_connected;
    /* 总控错峰(防浪涌) */
    bool     ch1_stagger_pending;
    uint32_t ch1_stagger_deadline;
    /* 计时 */
    uint32_t last_meter_ms;
    uint32_t last_notify_ms;
    float    last_reported_power;
    uint32_t low_power_since_ms;
    uint32_t ov_curr_since_ms;  /* 故障四路去抖计时(0=未越限) */
    uint32_t ov_vol_since_ms;
    uint32_t ov_pwr_since_ms;
    uint32_t ls_vol_since_ms;
} sock_state_t;

static sock_state_t s;
static OS_Mutex_t   s_lock;
static bool         s_inited = false;

/*===========================================================================*/
static void apply_relay_locked(void)
{
    for (uint8_t i = 0; i < HAL_RELAY_CH_MAX; i++) {
        hal_relay_set(i, s.ch[i]);
    }
}

static void notify_control_change(sock_src_t src, bool sw_changed, bool ch1_changed, bool ch2_changed)
{
    /* 向"非来源"通道广播变更状态 */
    if (src != SOCK_SRC_BLE) {
        if (sw_changed)   { socket_proto_notify_switch(s.ch[0] || s.ch[1]); }
        if (ch1_changed)  { socket_proto_notify_channel(1, s.ch[0]); }
        if (ch2_changed)  { socket_proto_notify_channel(2, s.ch[1]); }
    }
    if (src != SOCK_SRC_MQTT) {
        if (sw_changed)   { tm_prop_Switch_notify(NULL, s.ch[0] || s.ch[1], 0, 3000); }
        if (ch1_changed)  { tm_prop_switch_ch1_notify(NULL, s.ch[0], 0, 3000); }
        if (ch2_changed)  { tm_prop_switch_ch2_notify(NULL, s.ch[1], 0, 3000); }
    }
}

/*===========================================================================*/
void socket_dev_init(void)
{
    if (s_inited) {
        return;
    }
    OS_MutexCreate(&s_lock);
    memset(&s, 0, sizeof(s));
    s.rng_seed = (uint32_t)OS_GetTicks() | 0x80000000u;  /* 非零种子，随机定时用 */

    hal_board_init();
    param_init();

    /* 载入持久化配置 */
    uint8_t v8;
    param_get_u8(STORE_KEY_RSTATUS, &v8, 0);
    s.relay_status = v8;
    param_get_u8(STORE_KEY_LMODE, &s.light_mode, 0);
    param_get_u8(STORE_KEY_CLOCK, &s.child_lock, 0);
    param_get_u8(STORE_KEY_OVRCHG, &s.overcharge_enable, 0);
    param_get_u8(STORE_KEY_REMOTE, &s.remote_enable, 0);

    /* 上电状态：1=开 2=关 0=记忆(取上次通道态) */
    if (s.relay_status == 1) {
        s.ch[0] = true; s.ch[1] = true;
    } else if (s.relay_status == 2) {
        s.ch[0] = false; s.ch[1] = false;
    } else {
        uint8_t c1 = 0, c2 = 0;
        param_get_u8(STORE_KEY_CH1, &c1, 0);
        param_get_u8(STORE_KEY_CH2, &c2, 0);
        s.ch[0] = c1 ? true : false;
        s.ch[1] = c2 ? true : false;
    }

    /* 载入定时参数(仅恢复参数，倒计时不恢复) */
    if (param_get_blob(STORE_KEY_CYCLE, &s.cycle, sizeof(s.cycle)) == (int)sizeof(s.cycle)) {
        s.cycle_set = true;
    }
    if (param_get_blob(STORE_KEY_RANDOM, &s.random, sizeof(s.random)) == (int)sizeof(s.random)) {
        s.random_set = true;
    }
    if (param_get_blob(STORE_KEY_INCHING, &s.inching, sizeof(s.inching)) == (int)sizeof(s.inching)) {
        s.inching_set = true;
    }

    /* 电量累计：独立 append 日志存储(不走 KV)。 */
    energy_init();

    apply_relay_locked();
    s.last_meter_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS);
    s.last_notify_ms = s.last_meter_ms;
    s_inited = true;

    LOG(LOG_LVL_INFO, "[dev] init: ch1=%d ch2=%d relay_status=%d energy=%.3f kWh\r\n",
        (int)s.ch[0], (int)s.ch[1], (int)s.relay_status, (double)energy_get_kwh());
}

void socket_dev_set_ble_connected(bool on)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.ble_connected = on;
    hal_led_set_net(on || s.mqtt_connected);
    OS_MutexUnlock(&s_lock);
}

void socket_dev_set_mqtt_connected(bool on)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.mqtt_connected = on;
    hal_led_set_net(on || s.ble_connected);
    OS_MutexUnlock(&s_lock);
}

/*===========================================================================*/
/* 控制类 setter                                                              */
/*===========================================================================*/
void socket_dev_set_switch(bool on, sock_src_t src)
{
    bool c0, c1;
    bool sw_changed, ch0_changed, ch1_changed_now = false;

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    c0 = s.ch[0]; c1 = s.ch[1];

    /* ch0 总是立即动作 */
    s.ch[0] = on;
    hal_relay_set(0, on);
    save_u8_debounced(STORE_KEY_SWITCH, on ? 1 : 0);
    save_u8_debounced(STORE_KEY_CH1, on ? 1 : 0);
    ch0_changed = (c0 != on);

    if (on) {
        /* 合闸(ON)：ch1 错峰延后合闸，避免双路同时合闸的浪涌电流(7.3)。 */
        if (c1 != on) {
            uint32_t now_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS);
            s.ch1_stagger_pending  = true;
            s.ch1_stagger_deadline = now_ms + SWITCH_STAGGER_DELAY_MS;
        }
    } else {
        /* 分闸(OFF)：两路同步断开(无浪涌)，并取消挂起的错峰合闸。 */
        s.ch1_stagger_pending = false;
        s.ch[1] = false;
        hal_relay_set(1, false);
        save_u8_debounced(STORE_KEY_CH2, 0);
        ch1_changed_now = (c1 != false);
    }
    sw_changed = ((c0 || c1) != on) || ch0_changed || ch1_changed_now;
    OS_MutexUnlock(&s_lock);

    LOG(LOG_LVL_INFO, "[dev] set Switch=%d (src=%d)\r\n", (int)on, (int)src);
    notify_control_change(src, sw_changed, ch0_changed, ch1_changed_now);
}

void socket_dev_set_channel(uint8_t ch, bool on, sock_src_t src)
{
    uint8_t idx = ch - 1u;
    bool changed;
    if (idx >= HAL_RELAY_CH_MAX) {
        return;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    changed = (s.ch[idx] != on);
    s.ch[idx] = on;
    hal_relay_set(idx, on);
    save_u8_debounced((idx == 0) ? STORE_KEY_CH1 : STORE_KEY_CH2, on ? 1 : 0);
    OS_MutexUnlock(&s_lock);

    LOG(LOG_LVL_INFO, "[dev] set ch%d=%d (src=%d)\r\n", ch, (int)on, (int)src);
    if (changed) {
        notify_control_change(src, false, (idx == 0), (idx == 1));
    }
}

void socket_dev_set_countdown(const set_count_down_t *cd, sock_src_t src)
{
    uint32_t dur_ms;
    if (cd == NULL) {
        return;
    }
    dur_ms = ((uint32_t)cd->hours * 3600u + (uint32_t)cd->minutes * 60u + (uint32_t)cd->seconds) * 1000u;
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.countdown = *cd;
    s.countdown_active = (dur_ms > 0);
    s.countdown_end_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS) + dur_ms;
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[dev] countdown set: ch_en=0x%02X action=%d %02u:%02u:%02u (src=%d)\r\n",
        cd->channel_enable, (int)cd->action, cd->hours, cd->minutes, cd->seconds, (int)src);
    (void)src;
}

bool socket_dev_get_countdown_remaining(set_count_down_t *out)
{
    bool active;
    if (out == NULL) {
        return false;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    active = s.countdown_active;
    if (active) {
        uint32_t now_ms   = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS);
        uint32_t remain_ms = (s.countdown_end_ms > now_ms) ? (s.countdown_end_ms - now_ms) : 0u;
        uint32_t remain_s  = remain_ms / 1000u;
        out->channel_enable = s.countdown.channel_enable;
        out->action         = s.countdown.action;
        out->hours          = (uint8_t)(remain_s / 3600u);
        out->minutes        = (uint8_t)((remain_s / 60u) % 60u);
        out->seconds        = (uint8_t)(remain_s % 60u);
    } else {
        memset(out, 0, sizeof(*out));
    }
    OS_MutexUnlock(&s_lock);
    return active;
}

void socket_dev_set_cycle_timer(const set_cycle_timer_t *c, sock_src_t src)
{
    if (c == NULL) {
        return;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.cycle = *c;
    s.cycle_set = true;
    s.cycle_last_on = false;
    param_set_blob(STORE_KEY_CYCLE, c, sizeof(*c));
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[dev] cycle timer set (src=%d)\r\n", (int)src);
    if (src != SOCK_SRC_MQTT) {
        tm_prop_cycle_timer_notify(NULL, socket_proto_cycle_to_hex(), 0, 3000);
    }
}

void socket_dev_set_random_timer(const set_random_timer_t *r, sock_src_t src)
{
    if (r == NULL) {
        return;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.random = *r;
    s.random_set = true;
    s.random_last_on = false;
    param_set_blob(STORE_KEY_RANDOM, r, sizeof(*r));
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[dev] random timer set (src=%d)\r\n", (int)src);
    if (src != SOCK_SRC_MQTT) {
        tm_prop_random_timer_notify(NULL, socket_proto_random_to_hex(), 0, 3000);
    }
}

void socket_dev_set_inching(const set_inching_sw_t *i, sock_src_t src)
{
    if (i == NULL) {
        return;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.inching = *i;
    s.inching_set = true;
    param_set_blob(STORE_KEY_INCHING, i, sizeof(*i));
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[dev] inching set: ch_en=0x%02X inch=%u (src=%d)\r\n",
        i->channel_enable, i->inch_time, (int)src);
    if (src != SOCK_SRC_MQTT) {
        tm_prop_switch_inching_notify(NULL, socket_proto_inching_to_hex(), 0, 3000);
    }
    /* 点动执行需按键触发(无实体键)，此处仅存参+上报。 */
}

void socket_dev_set_relay_status(uint8_t mode, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.relay_status = mode;
    save_u8_debounced(STORE_KEY_RSTATUS, mode);
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[dev] relay_status=%d (src=%d)\r\n", mode, (int)src);
    if (src != SOCK_SRC_MQTT) { tm_prop_relay_status_notify(NULL, mode, 0, 3000); }
}

void socket_dev_set_light_mode(uint8_t mode, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.light_mode = mode;
    save_u8_debounced(STORE_KEY_LMODE, mode);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_light_mode_notify(NULL, mode, 0, 3000); }
}

void socket_dev_set_child_lock(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.child_lock = on ? 1 : 0;
    save_u8_debounced(STORE_KEY_CLOCK, s.child_lock);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_child_lock_notify(NULL, on, 0, 3000); }
}

void socket_dev_set_overcharge(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.overcharge_enable = on ? 1 : 0;
    save_u8_debounced(STORE_KEY_OVRCHG, s.overcharge_enable);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_overcharge_enable_notify(NULL, on, 0, 3000); }
}

void socket_dev_set_remote(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.remote_enable = on ? 1 : 0;
    save_u8_debounced(STORE_KEY_REMOTE, s.remote_enable);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_remote_enable_notify(NULL, on, 0, 3000); }
}

/*===========================================================================*/
/* 读侧 getter                                                                */
/*===========================================================================*/
bool socket_dev_get_switch(void)        { bool v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.ch[0] || s.ch[1]; OS_MutexUnlock(&s_lock); return v; }
bool socket_dev_get_channel(uint8_t ch) { bool v = false; uint8_t idx = ch - 1u; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); if (idx < HAL_RELAY_CH_MAX) v = s.ch[idx]; OS_MutexUnlock(&s_lock); return v; }
float socket_dev_get_voltage(void)      { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.voltage; OS_MutexUnlock(&s_lock); return v; }
float socket_dev_get_current(void)      { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.current; OS_MutexUnlock(&s_lock); return v; }
float socket_dev_get_power(void)        { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.power;   OS_MutexUnlock(&s_lock); return v; }
float socket_dev_get_energy(void)       { return energy_get_kwh(); }   /* 由 socket_energy 模块管理 */
uint8_t socket_dev_get_relay_status(void){ uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.relay_status; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_dev_get_light_mode(void) { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.light_mode; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_dev_get_child_lock(void) { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.child_lock; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_dev_get_overcharge(void) { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.overcharge_enable; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_dev_get_remote(void)     { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.remote_enable; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_dev_get_fault(void)      { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.fault; OS_MutexUnlock(&s_lock); return v; }

void socket_dev_get_cycle_timer(set_cycle_timer_t *out)  { if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.cycle; OS_MutexUnlock(&s_lock); } }
void socket_dev_get_random_timer(set_random_timer_t *out){ if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.random; OS_MutexUnlock(&s_lock); } }
void socket_dev_get_inching(set_inching_sw_t *out)       { if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.inching; OS_MutexUnlock(&s_lock); } }

/*===========================================================================*/
/* 周期：计量                                                                 */
/*===========================================================================*/
static void post_meter_mqtt(float v, float i, float p, float e)
{
    void *res = tm_data_create();
    if (res == NULL) {
        return;
    }
    tm_data_set_float(res, "Voltage", v, 0);
    tm_data_set_float(res, "Current", i, 0);
    tm_data_set_float(res, "Power", p, 0);
    tm_data_set_float(res, "PowerConsumption", e, 0);
    tm_post_property(res, 3000);   /* res 在内部释放 */
}

/* 单路故障去抖：over=当前是否越限。返回是否已持续越限达去抖时长(用于上升沿判决)。 */
static bool fault_chan_sustained(bool over, uint32_t now_ms, uint32_t *since_ms)
{
    if (over) {
        if (*since_ms == 0u) {
            *since_ms = now_ms;
        }
        return ((now_ms - *since_ms) >= FAULT_DEBOUNCE_MS);
    }
    *since_ms = 0u;
    return false;
}

void socket_dev_meter_tick(uint32_t now_ms)
{
    float v, i, p;
    bool do_notify = false;
    bool overcharge_cut = false;
    bool fault_trigger = false;
    uint8_t fault_code = 0;

    hal_meter_read(&v, &i, &p);

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    {
        s.last_meter_ms = now_ms;
        s.voltage = v;
        s.current = i;
        s.power = p;

        /* 上报策略(7.5)：周期上报 OR 变化量触发(受最小间隔地板约束)。 */
        {
            bool periodic = ((now_ms - s.last_notify_ms) >= METER_NOTIFY_PERIOD_MS);
            bool delta = false;
            if (!periodic) {
                float ref   = s.last_reported_power;
                float adiff = (p > ref) ? (p - ref) : (ref - p);
                float thr   = METER_REPORT_PWR_DELTA_W
                            + METER_REPORT_PWR_DELTA_PCT * ((ref > 0.0f) ? ref : 0.0f);
                delta = (adiff >= thr);
            }
            if (periodic || (delta && ((now_ms - s.last_notify_ms) >= METER_REPORT_MIN_MS))) {
                do_notify = true;
                s.last_notify_ms = now_ms;
                s.last_reported_power = p;
            }
        }

        /* 过充看护(7.8)：带载时功率低于阈值且持续 → 自动断开。 */
        if (s.overcharge_enable && (s.ch[0] || s.ch[1])) {
            if (p < OVERCHARGE_POWER_THR_W) {
                if (s.low_power_since_ms == 0u) {
                    s.low_power_since_ms = now_ms;
                } else if ((now_ms - s.low_power_since_ms) >= OVERCHARGE_DURATION_MS) {
                    overcharge_cut = true;
                    s.low_power_since_ms = 0u;
                }
            } else {
                s.low_power_since_ms = 0u;
            }
        } else {
            s.low_power_since_ms = 0u;
        }

        /* 故障保护(7.9)：仅带载时评估(避免分闸后负载侧0V被误判欠压)；锁定后不再重报。 */
        if ((s.ch[0] || s.ch[1]) && !s.fault_latched) {
            bool sus_curr = fault_chan_sustained((i > FAULT_OV_CURR_A), now_ms, &s.ov_curr_since_ms);
            bool sus_vol  = fault_chan_sustained((v > FAULT_OV_VOL_V),  now_ms, &s.ov_vol_since_ms);
            bool sus_pwr  = fault_chan_sustained((p > FAULT_OV_PWR_W),  now_ms, &s.ov_pwr_since_ms);
            bool sus_ls   = fault_chan_sustained((v < FAULT_LS_VOL_V),  now_ms, &s.ls_vol_since_ms);
            if (sus_curr)      { fault_code = 0; fault_trigger = true; }
            else if (sus_vol)  { fault_code = 1; fault_trigger = true; }
            else if (sus_pwr)  { fault_code = 2; fault_trigger = true; }
            else if (sus_ls)   { fault_code = 3; fault_trigger = true; }
            if (fault_trigger) {
                s.fault = fault_code;
                s.fault_latched = true;
            }
        } else {
            s.ov_curr_since_ms = 0u;
            s.ov_vol_since_ms  = 0u;
            s.ov_pwr_since_ms  = 0u;
            s.ls_vol_since_ms  = 0u;
        }
    }
    OS_MutexUnlock(&s_lock);

    /* 电量累计 + 存盘(append 日志，模块内部门控，不走 KV) */
    energy_acc_power(p, now_ms);
    energy_flush_tick(now_ms);

    if (do_notify) {
        uint16_t cur_u16 = (uint16_t)(i * 100.0f + 0.5f);
        uint16_t vol_u16 = (uint16_t)(v * 100.0f + 0.5f);
        uint16_t pwr_u16 = (uint16_t)(p * 100.0f + 0.5f);
        uint16_t eng_u16 = (uint16_t)(socket_dev_get_energy() * 100.0f + 0.5f);
        socket_proto_notify_meter(cur_u16, vol_u16, pwr_u16, eng_u16);   /* BLE */
        post_meter_mqtt(v, i, p, socket_dev_get_energy());               /* MQTT */
    }

    if (overcharge_cut) {
        LOG(LOG_LVL_WARN, "[dev] overcharge protection: cut power\r\n");
        socket_dev_set_switch(false, SOCK_SRC_LOCAL);   /* 通知 BLE+MQTT */
    }

    if (fault_trigger) {
        LOG(LOG_LVL_ERROR, "[dev] fault %u: cut power (latched)\r\n", (unsigned)fault_code);
        socket_dev_set_switch(false, SOCK_SRC_LOCAL);              /* 保护性断电 */
        socket_proto_notify_fault(fault_code);                     /* BLE 告警 */
        tm_prop_fault_notify(NULL, (int32_t)fault_code, 0, 3000);  /* MQTT 告警 */
    }
}

/*===========================================================================*/
/* 周期：定时引擎                                                             */
/*===========================================================================*/
/* 按 channel_enable 位掩码把使能通道设为 on，并防抖落盘。调用者持锁。 */
static void apply_timer_channels_locked(uint8_t channel_enable, bool on)
{
    if (channel_enable & 0x01u) { s.ch[0] = on; hal_relay_set(0, on); }
    if (channel_enable & 0x02u) { s.ch[1] = on; hal_relay_set(1, on); }
    save_u8_debounced(STORE_KEY_CH1, s.ch[0] ? 1 : 0);
    save_u8_debounced(STORE_KEY_CH2, s.ch[1] ? 1 : 0);
}

static bool week_bit_valid(uint8_t week, uint8_t weekday)
{
    return (weekday >= 1u) && (weekday <= 7u) && ((week & (1u << (weekday - 1u))) != 0u);
}

static void eval_cycle_random_locked(uint16_t minutes, uint8_t weekday)
{
    /* ---- 循环定时(7.4)：窗口内按 on_time/off_time 交替通断 ---- */
    if (s.cycle_set) {
        bool in_window = week_bit_valid(s.cycle.week, weekday)
                      && (minutes >= s.cycle.start_time) && (minutes <= s.cycle.end_time);
        bool want_on = false;
        if (in_window) {
            uint32_t period  = (uint32_t)s.cycle.on_time + (uint32_t)s.cycle.off_time;
            if (period == 0u) {
                want_on = true;   /* on/off 均为 0：整个窗口常开(兜底) */
            } else {
                uint32_t elapsed = (uint32_t)minutes - (uint32_t)s.cycle.start_time;
                uint32_t phase   = elapsed % period;
                want_on = (phase < (uint32_t)s.cycle.on_time);
            }
        }
        if (want_on != s.cycle_last_on) {
            s.cycle_last_on = want_on;
            if (in_window || (s.cycle.channel_enable != 0u)) {
                apply_timer_channels_locked(s.cycle.channel_enable, want_on);
                LOG(LOG_LVL_INFO, "[dev] cycle -> %s (min=%u)\r\n", want_on ? "ON" : "OFF", minutes);
            }
        }
    }

    /* ---- 随机定时(7.4 防盗占空)：窗口内随机翻转通断，强制最小驻留 ---- */
    if (s.random_set) {
        bool in_window = week_bit_valid(s.random.week, weekday)
                      && (minutes >= s.random.start_time) && (minutes <= s.random.end_time);
        if (in_window != s.random_last_in_window) {
            /* 进/出窗口：统一先关断(进窗口后由随机翻转决定何时开)。 */
            s.random_last_in_window = in_window;
            s.random_last_on = false;
            s.random_last_toggle_min = minutes;   /* 进窗口时重置驻留计时 */
            apply_timer_channels_locked(s.random.channel_enable, false);
            LOG(LOG_LVL_INFO, "[dev] random window %s\r\n", in_window ? "enter" : "exit");
        }
        if (in_window) {
            uint16_t since = (uint16_t)(minutes - s.random_last_toggle_min);
            if (since >= RANDOM_MIN_DWELL_MIN) {
                /* LCG 推进一位，取中字节做均匀分布判决。 */
                s.rng_seed = s.rng_seed * 1103515245u + 12345u;
                if (((s.rng_seed >> 16u) & 0xFFu) < (256u / RANDOM_TOGGLE_PROB)) {
                    s.random_last_on = !s.random_last_on;
                    s.random_last_toggle_min = minutes;
                    apply_timer_channels_locked(s.random.channel_enable, s.random_last_on);
                    LOG(LOG_LVL_INFO, "[dev] random -> %s (min=%u)\r\n", s.random_last_on ? "ON" : "OFF", minutes);
                }
            }
        }
    }
}

void socket_dev_timer_tick(uint32_t now_ms)
{
    /* 倒计时(相对时长，不依赖 SNTP) */
    bool cd_fire = false;
    set_count_down_t cd;
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    if (s.countdown_active && (now_ms >= s.countdown_end_ms)) {
        cd = s.countdown;
        s.countdown_active = false;
        cd_fire = true;
    }
    OS_MutexUnlock(&s_lock);

    if (cd_fire) {
        bool on = (cd.action != 0);
        LOG(LOG_LVL_INFO, "[dev] countdown expire -> ch_en=0x%02X %s\r\n", cd.channel_enable, on ? "ON" : "OFF");
        if (cd.channel_enable & 0x01u) { socket_dev_set_channel(1, on, SOCK_SRC_LOCAL); }
        if (cd.channel_enable & 0x02u) { socket_dev_set_channel(2, on, SOCK_SRC_LOCAL); }
    }

    /* 循环/随机：每分钟评估一次，依赖 SNTP 墙钟 */
    if (socket_clock_synced()) {
        uint16_t minutes = socket_clock_minutes_of_day();
        uint8_t  weekday = socket_clock_weekday();
        bool eval = false;
        OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
        if (minutes != s.timer_last_min) {
            s.timer_last_min = minutes;
            eval = true;
        }
        if (eval) {
            eval_cycle_random_locked(minutes, weekday);
        }
        OS_MutexUnlock(&s_lock);
    }
    (void)now_ms;
}

/*===========================================================================*/
/* 周期：本地 UI(按键 + 指示灯)                                              */
/*===========================================================================*/
void socket_dev_ui_tick(uint32_t now_ms)
{
    /* 错峰合闸到期：补合 ch1(总控 ON 时延后的第二通道,防浪涌)。 */
    {
        bool apply = false;
        OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
        if (s.ch1_stagger_pending && ((int32_t)(now_ms - s.ch1_stagger_deadline) >= 0)) {
            s.ch1_stagger_pending = false;
            apply = true;
        }
        OS_MutexUnlock(&s_lock);
        if (apply) {
            socket_dev_set_channel(1, true, SOCK_SRC_LOCAL);
        }
    }

    /* 按键事件分发 */
    hal_key_evt_t evt = hal_key_poll(now_ms);
    switch (evt) {
    case HAL_KEY_EVT_SHORT_PRESS:
        /* 童锁开启时劫持本地短按(7.7)：忽略开关动作，仅提示。 */
        if (socket_dev_get_child_lock()) {
            LOG(LOG_LVL_INFO, "[dev] short-press hijacked by child lock\r\n");
        } else {
            socket_dev_set_switch(!socket_dev_get_switch(), SOCK_SRC_LOCAL);
        }
        break;
    case HAL_KEY_EVT_MULTI_PRESS:
        /* 多击：童锁解锁/加锁(本地触发，通知 BLE+MQTT)。童锁下仍允许。 */
        socket_dev_set_child_lock(!socket_dev_get_child_lock(), SOCK_SRC_LOCAL);
        break;
    case HAL_KEY_EVT_LONG_PRESS:
        /* 长按(>2s)：重置配网(清 WiFi 凭据 + 软重启)。 */
        LOG(LOG_LVL_WARN, "[dev] long-press: reset pairing\r\n");
        hal_system_reset_pairing();
        break;
    default:
        break;
    }

    hal_led_tick(now_ms, socket_dev_get_switch(), socket_dev_get_light_mode());
}

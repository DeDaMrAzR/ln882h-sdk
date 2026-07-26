/**
 * @file socket_dev.c
 * @brief 插座设备状态模型 + 业务逻辑实现。
 */

#include "socket_dev.h"
#include "socket_hal.h"
#include "socket_store.h"
#include "socket_clock.h"
#include "socket_proto.h"       /* BLE 通知 */
#include "onenet.h"             /* tm_data_*/tm_post_property */
#include "usr_onenet_tm_user.h" /* tm_prop_*_notify (MQTT 上报) */
#include "ln_kv_api.h"          /* 电量(float) 直存 KV */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

/* 过充保护(基础软件版)：功率低于阈值且持续超过此时长 → 自动断开。 */
#define OVERCHARGE_POWER_THR_W       (2.0f)
#define OVERCHARGE_DURATION_MS       (60u * 1000u)

/* 计量上报/电量存盘周期 */
#define METER_NOTIFY_PERIOD_MS       (5u * 1000u)
#define ENERGY_SAVE_PERIOD_MS        (60u * 1000u)

typedef struct {
    /* 开关 */
    bool ch[2];                 /* ch1=idx0, ch2=idx1 */
    /* 计量 */
    float voltage;
    float current;
    float power;
    float energy;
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
    uint16_t          timer_last_min;
    set_inching_sw_t  inching;
    bool              inching_set;
    /* 配置 */
    uint8_t relay_status;       /* 0=记忆 1=开 2=关 */
    uint8_t light_mode;
    uint8_t child_lock;
    uint8_t overcharge_enable;
    uint8_t remote_enable;
    uint8_t fault;
    /* 连接 */
    bool ble_connected;
    bool mqtt_connected;
    /* 计时 */
    uint32_t last_meter_ms;
    uint32_t last_notify_ms;
    uint32_t last_energy_save_ms;
    uint32_t low_power_since_ms;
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

    hal_board_init();
    store_init();

    /* 载入持久化配置 */
    uint8_t v8;
    store_get_u8(STORE_KEY_RSTATUS, &v8, 0);
    s.relay_status = v8;
    store_get_u8(STORE_KEY_LMODE, &s.light_mode, 0);
    store_get_u8(STORE_KEY_CLOCK, &s.child_lock, 0);
    store_get_u8(STORE_KEY_OVRCHG, &s.overcharge_enable, 0);
    store_get_u8(STORE_KEY_REMOTE, &s.remote_enable, 0);

    /* 上电状态：1=开 2=关 0=记忆(取上次通道态) */
    if (s.relay_status == 1) {
        s.ch[0] = true; s.ch[1] = true;
    } else if (s.relay_status == 2) {
        s.ch[0] = false; s.ch[1] = false;
    } else {
        uint8_t c1 = 0, c2 = 0;
        store_get_u8(STORE_KEY_CH1, &c1, 0);
        store_get_u8(STORE_KEY_CH2, &c2, 0);
        s.ch[0] = c1 ? true : false;
        s.ch[1] = c2 ? true : false;
    }

    /* 载入定时参数(仅恢复参数，倒计时不恢复) */
    if (store_get_blob(STORE_KEY_CYCLE, &s.cycle, sizeof(s.cycle)) == (int)sizeof(s.cycle)) {
        s.cycle_set = true;
    }
    if (store_get_blob(STORE_KEY_RANDOM, &s.random, sizeof(s.random)) == (int)sizeof(s.random)) {
        s.random_set = true;
    }
    if (store_get_blob(STORE_KEY_INCHING, &s.inching, sizeof(s.inching)) == (int)sizeof(s.inching)) {
        s.inching_set = true;
    }

    size_t en_len = 0;
    if (ln_kv_has_key(STORE_KEY_ENERGY)) {
        float e = 0;
        if (ln_kv_get(STORE_KEY_ENERGY, &e, sizeof(float), &en_len) == KV_ERR_NONE) {
            s.energy = e;
        }
    }

    apply_relay_locked();
    s.last_meter_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS);
    s.last_notify_ms = s.last_meter_ms;
    s.last_energy_save_ms = s.last_meter_ms;
    s_inited = true;

    LOG(LOG_LVL_INFO, "[dev] init: ch1=%d ch2=%d relay_status=%d energy=%.3f\r\n",
        (int)s.ch[0], (int)s.ch[1], (int)s.relay_status, (double)s.energy);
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
    bool c1, c2;
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    c1 = s.ch[0]; c2 = s.ch[1];
    s.ch[0] = on; s.ch[1] = on;
    apply_relay_locked();
    store_set_u8(STORE_KEY_SWITCH, on ? 1 : 0);
    store_set_u8(STORE_KEY_CH1, on ? 1 : 0);
    store_set_u8(STORE_KEY_CH2, on ? 1 : 0);
    OS_MutexUnlock(&s_lock);

    LOG(LOG_LVL_INFO, "[dev] set Switch=%d (src=%d)\r\n", (int)on, (int)src);
    notify_control_change(src, true, (c1 != on), (c2 != on));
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
    store_set_u8((idx == 0) ? STORE_KEY_CH1 : STORE_KEY_CH2, on ? 1 : 0);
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

void socket_dev_set_cycle_timer(const set_cycle_timer_t *c, sock_src_t src)
{
    if (c == NULL) {
        return;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.cycle = *c;
    s.cycle_set = true;
    s.cycle_last_on = false;
    store_set_blob(STORE_KEY_CYCLE, c, sizeof(*c));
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
    store_set_blob(STORE_KEY_RANDOM, r, sizeof(*r));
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
    store_set_blob(STORE_KEY_INCHING, i, sizeof(*i));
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
    store_set_u8(STORE_KEY_RSTATUS, mode);
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[dev] relay_status=%d (src=%d)\r\n", mode, (int)src);
    if (src != SOCK_SRC_MQTT) { tm_prop_relay_status_notify(NULL, mode, 0, 3000); }
}

void socket_dev_set_light_mode(uint8_t mode, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.light_mode = mode;
    store_set_u8(STORE_KEY_LMODE, mode);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_light_mode_notify(NULL, mode, 0, 3000); }
}

void socket_dev_set_child_lock(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.child_lock = on ? 1 : 0;
    store_set_u8(STORE_KEY_CLOCK, s.child_lock);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_child_lock_notify(NULL, on, 0, 3000); }
}

void socket_dev_set_overcharge(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.overcharge_enable = on ? 1 : 0;
    store_set_u8(STORE_KEY_OVRCHG, s.overcharge_enable);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_overcharge_enable_notify(NULL, on, 0, 3000); }
}

void socket_dev_set_remote(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.remote_enable = on ? 1 : 0;
    store_set_u8(STORE_KEY_REMOTE, s.remote_enable);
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
float socket_dev_get_energy(void)       { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.energy;  OS_MutexUnlock(&s_lock); return v; }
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

void socket_dev_meter_tick(uint32_t now_ms)
{
    float v, i, p;
    bool do_notify = false;
    bool do_save = false;
    bool overcharge_cut = false;

    hal_meter_read(&v, &i, &p);

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    {
        uint32_t dt = now_ms - s.last_meter_ms;
        s.last_meter_ms = now_ms;
        s.voltage = v;
        s.current = i;
        s.power = p;
        s.energy += p * (float)dt / 3600000.0f;   /* kWh */

        if ((now_ms - s.last_notify_ms) >= METER_NOTIFY_PERIOD_MS) {
            s.last_notify_ms = now_ms;
            do_notify = true;
        }
        if ((now_ms - s.last_energy_save_ms) >= ENERGY_SAVE_PERIOD_MS) {
            s.last_energy_save_ms = now_ms;
            do_save = true;
        }

        /* 过充看护(基础) */
        if (s.overcharge_enable && (s.ch[0] || s.ch[1])) {
            if (p < OVERCHARGE_POWER_THR_W) {
                if (s.low_power_since_ms == 0) {
                    s.low_power_since_ms = now_ms;
                } else if ((now_ms - s.low_power_since_ms) >= OVERCHARGE_DURATION_MS) {
                    overcharge_cut = true;
                    s.low_power_since_ms = 0;
                }
            } else {
                s.low_power_since_ms = 0;
            }
        } else {
            s.low_power_since_ms = 0;
        }
    }
    OS_MutexUnlock(&s_lock);

    if (do_save) {
        float e = socket_dev_get_energy();
        ln_kv_set(STORE_KEY_ENERGY, &e, sizeof(float));
    }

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
        socket_proto_notify_fault(0);                   /* TODO: 定义过充故障码 */
    }
}

/*===========================================================================*/
/* 周期：定时引擎                                                             */
/*===========================================================================*/
static void eval_cycle_random_locked(uint16_t minutes, uint8_t weekday)
{
    /* 循环定时：在 [start_time, end_time] 窗口内(且当日 week 位有效)→ 通道开。基础语义。 */
    if (s.cycle_set) {
        bool in_window = false;
        if ((weekday >= 1) && (weekday <= 7) && (s.cycle.week & (1u << (weekday - 1u)))) {
            if ((minutes >= s.cycle.start_time) && (minutes <= s.cycle.end_time)) {
                in_window = true;
            }
        }
        if (in_window != s.cycle_last_on) {
            s.cycle_last_on = in_window;
            if (s.cycle.channel_enable & 0x01u) {
                s.ch[0] = in_window; hal_relay_set(0, in_window);
            }
            if (s.cycle.channel_enable & 0x02u) {
                s.ch[1] = in_window; hal_relay_set(1, in_window);
            }
            store_set_u8(STORE_KEY_CH1, s.ch[0] ? 1 : 0);
            store_set_u8(STORE_KEY_CH2, s.ch[1] ? 1 : 0);
            LOG(LOG_LVL_INFO, "[dev] cycle trigger -> %s\r\n", in_window ? "ON" : "OFF");
        }
    }
    /* 随机定时：窗口内开(基础)；真实随机 on/off 分布待按 BLE 文档细化。 */
    if (s.random_set) {
        bool in_window = false;
        if ((weekday >= 1) && (weekday <= 7) && (s.random.week & (1u << (weekday - 1u)))) {
            if ((minutes >= s.random.start_time) && (minutes <= s.random.end_time)) {
                in_window = true;
            }
        }
        if (in_window != s.random_last_on) {
            s.random_last_on = in_window;
            LOG(LOG_LVL_INFO, "[dev] random window -> %s\r\n", in_window ? "ON" : "OFF");
            /* 随机定时不直接强控继电器，避免与循环/手动冲突；仅记录窗口状态。 */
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
    hal_key_evt_t evt = hal_key_poll(now_ms);

    switch (evt) {
    case HAL_KEY_EVT_SHORT_PRESS:
        /* 短按：总开关翻转(本地触发，通知 BLE+MQTT)。 */
        socket_dev_set_switch(!socket_dev_get_switch(), SOCK_SRC_LOCAL);
        break;
    case HAL_KEY_EVT_MULTI_PRESS:
        /* 多击：童锁切换。 */
        socket_dev_set_child_lock(!socket_dev_get_child_lock(), SOCK_SRC_LOCAL);
        break;
    case HAL_KEY_EVT_LONG_PRESS:
        /* 长按：重置配网(TODO: 清除 WiFi 凭据 + 重启)。 */
        LOG(LOG_LVL_WARN, "[dev] long-press: reset pairing (TODO clear cred + reboot)\r\n");
        break;
    default:
        break;
    }

    hal_led_tick(now_ms, socket_dev_get_switch(), socket_dev_get_light_mode());
}

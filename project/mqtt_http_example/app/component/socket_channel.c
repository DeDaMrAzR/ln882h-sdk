/**
 * @file socket_channel.c
 * @brief 通道/总控 + 本地 UI + 通道相关配置属性 实现。
 */
#include "socket_channel.h"
#include "socket_hal.h"
#include "socket_param.h"
#include "socket_proto.h"        /* BLE 通知 */
#include "socket_meter.h"        /* 故障锁定：拦截开继电器 */
#include "socket_factory.h"      /* 产测：短按转发 + LED 优先级 */
#include "usr_onenet_tm_user.h"  /* tm_prop_*_notify (MQTT 上报) */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

/* 频繁操作(继电器/配置)：防抖落盘。 */
#define save_u8_debounced(k, v)   param_set_u8_later((k), (v), PARAM_DEFAULT_DEBOUNCE_MS)

typedef struct {
    bool    ch[SOCK_CH_MAX];      /* ch[i] = 通道 i+1 */
    uint8_t relay_status;          /* 0=记忆 1=开 2=关 */
    uint8_t light_mode;
    uint8_t child_lock;
    uint8_t remote_enable;
    bool    ble_connected;
    bool    mqtt_connected;
    /* 总控错峰(防浪涌)：ON 时 ch1..chN 顺序延后合闸 */
    bool     stagger_active;
    uint8_t  stagger_next;
    uint32_t stagger_deadline;
} ch_state_t;

static ch_state_t s;
static OS_Mutex_t s_lock;

/*===========================================================================*/
static bool any_ch_on_locked(void)
{
    uint8_t i;
    for (i = 0; i < SOCK_CH_MAX; i++) {
        if (s.ch[i]) { return true; }
    }
    return false;
}

static void apply_relay_locked(void)
{
    uint8_t i;
    for (i = 0; i < SOCK_CH_MAX; i++) {
        hal_relay_set(i, s.ch[i]);
    }
}

/* ch_changed_mask：bit i 置位 = 通道 i+1 变化。向"非来源"通道广播。 */
static void notify_control_change(sock_src_t src, bool sw_changed, uint8_t ch_changed_mask)
{
    bool sw;
    bool ch_on[SOCK_CH_MAX];
    uint8_t i;

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    sw = any_ch_on_locked();
    for (i = 0; i < SOCK_CH_MAX; i++) { ch_on[i] = s.ch[i]; }
    OS_MutexUnlock(&s_lock);

    if (src != SOCK_SRC_BLE) {
        if (sw_changed) { socket_proto_notify_switch(sw); }
        for (i = 0; i < SOCK_CH_MAX; i++) {
            if (ch_changed_mask & (uint8_t)(1u << i)) {
                socket_proto_notify_channel((uint8_t)(i + 1u), ch_on[i]);
            }
        }
    }
    if (src != SOCK_SRC_MQTT) {
        /* 总控 Switch 不主动上报(云端开关状态只认 switch_N)；
         * Switch 仍可被云端 set / property/get 读写。 */
        for (i = 0; i < SOCK_CH_MAX; i++) {
            if (ch_changed_mask & (uint8_t)(1u << i)) {
                tm_prop_switch_ch_notify((uint8_t)(i + 1u), ch_on[i]);
            }
        }
    }
}

/*===========================================================================*/
void socket_channel_init(void)
{
    OS_MutexCreate(&s_lock);
    memset(&s, 0, sizeof(s));

    hal_board_init();
    param_init();

    /* 载入通道相关持久化配置 */
    uint8_t v8;
    param_get_u8(STORE_KEY_RSTATUS, &v8, 0);
    s.relay_status = v8;
    param_get_u8(STORE_KEY_LMODE, &s.light_mode, 0);
    param_get_u8(STORE_KEY_CLOCK, &s.child_lock, 0);
    param_get_u8(STORE_KEY_REMOTE, &s.remote_enable, 0);

    /* 上电状态：1=开 2=关 0=记忆(取上次各通道态) */
    if (s.relay_status == 1u) {
        for (uint8_t i = 0; i < SOCK_CH_MAX; i++) { s.ch[i] = true; }
    } else if (s.relay_status == 2u) {
        for (uint8_t i = 0; i < SOCK_CH_MAX; i++) { s.ch[i] = false; }
    } else {
        for (uint8_t i = 0; i < SOCK_CH_MAX; i++) {
            uint8_t cv = 0;
            param_get_u8(store_key_ch((uint8_t)(i + 1u)), &cv, 0);
            s.ch[i] = cv ? true : false;
        }
    }

    apply_relay_locked();

    LOG(LOG_LVL_INFO, "[ch] init: ch=%u relay_status=%d\r\n",
        (unsigned)SOCK_CH_MAX, (int)s.relay_status);
}

void socket_channel_set_ble_connected(bool on)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.ble_connected = on;
    hal_led_set_net(on || s.mqtt_connected);
    OS_MutexUnlock(&s_lock);
}

void socket_channel_set_mqtt_connected(bool on)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.mqtt_connected = on;
    hal_led_set_net(on || s.ble_connected);
    OS_MutexUnlock(&s_lock);
}

/*===========================================================================*/
void socket_channel_set_switch(bool on, sock_src_t src)
{
    bool sw_before, sw_changed;
    uint8_t ch_changed_mask = 0;

    /* 故障锁定中(过流/过压/过载/欠压未恢复)：拒绝任何来源的开继电器请求。 */
    if (on && socket_meter_fault_blocked()) {
        LOG(LOG_LVL_WARN, "[ch] Switch ON rejected: fault active (src=%d)\r\n", (int)src);
        return;
    }

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    sw_before = any_ch_on_locked();

    if (on) {
        bool c0 = s.ch[0];
        s.ch[0] = true;
        hal_relay_set(0, true);
        save_u8_debounced(STORE_KEY_SWITCH, 1);
        save_u8_debounced(store_key_ch(1), 1);
        if (!c0) { ch_changed_mask |= 0x01u; }
        /* 其余通道：错峰延后合闸(防浪涌)，否则立即合闸 */
        if (SOCK_SWITCH_STAGGER_EN && (SOCK_CH_MAX > 1u)) {
            uint32_t now_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS);
            s.stagger_active   = true;
            s.stagger_next     = 1;
            s.stagger_deadline = now_ms + SOCK_SWITCH_STAGGER_MS;
        } else {
            for (uint8_t i = 1; i < SOCK_CH_MAX; i++) {
                bool ci = s.ch[i];
                s.ch[i] = true;
                hal_relay_set(i, true);
                save_u8_debounced(store_key_ch((uint8_t)(i + 1u)), 1);
                if (!ci) { ch_changed_mask |= (uint8_t)(1u << i); }
            }
        }
    } else {
        s.stagger_active = false;
        for (uint8_t i = 0; i < SOCK_CH_MAX; i++) {
            bool ci = s.ch[i];
            s.ch[i] = false;
            hal_relay_set(i, false);
            save_u8_debounced(store_key_ch((uint8_t)(i + 1u)), 0);
            if (ci) { ch_changed_mask |= (uint8_t)(1u << i); }
        }
        save_u8_debounced(STORE_KEY_SWITCH, 0);
    }
    sw_changed = (sw_before != on) || (ch_changed_mask != 0u);
    OS_MutexUnlock(&s_lock);

    LOG(LOG_LVL_INFO, "[ch] set Switch=%d (src=%d)\r\n", (int)on, (int)src);
    notify_control_change(src, sw_changed, ch_changed_mask);
}

void socket_channel_set_channel(uint8_t ch, bool on, sock_src_t src)
{
    uint8_t idx = ch - 1u;
    bool changed;
    if ((ch == 0u) || (idx >= SOCK_CH_MAX)) {
        return;
    }
    /* 故障锁定中：拒绝任何来源的开继电器请求(按键/BLE/MQTT/定时/错峰补合)。 */
    if (on && socket_meter_fault_blocked()) {
        LOG(LOG_LVL_WARN, "[ch] ch%u ON rejected: fault active (src=%d)\r\n", (unsigned)ch, (int)src);
        return;
    }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    changed = (s.ch[idx] != on);
    s.ch[idx] = on;
    hal_relay_set(idx, on);
    save_u8_debounced(store_key_ch(ch), on ? 1 : 0);
    OS_MutexUnlock(&s_lock);

    LOG(LOG_LVL_INFO, "[ch] set ch%u=%d (src=%d)\r\n", (unsigned)ch, (int)on, (int)src);
    if (changed) {
        notify_control_change(src, false, (uint8_t)(1u << idx));
    }
}

bool socket_channel_get_switch(void)   { bool v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = any_ch_on_locked(); OS_MutexUnlock(&s_lock); return v; }
bool socket_channel_get_channel(uint8_t ch) { bool v = false; uint8_t idx = ch - 1u; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); if (idx < SOCK_CH_MAX) v = s.ch[idx]; OS_MutexUnlock(&s_lock); return v; }
bool socket_channel_any_on(void)       { return socket_channel_get_switch(); }

/*===========================================================================*/
/* 通道相关配置属性                                                           */
/*===========================================================================*/
void socket_channel_set_relay_status(uint8_t mode, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.relay_status = mode;
    save_u8_debounced(STORE_KEY_RSTATUS, mode);
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[ch] relay_status=%d (src=%d)\r\n", mode, (int)src);
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) { tm_prop_relay_status_notify(NULL, mode, 0, 3000); }
#else
    (void)src;
#endif
}

void socket_channel_set_light_mode(uint8_t mode, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.light_mode = mode;
    save_u8_debounced(STORE_KEY_LMODE, mode);
    OS_MutexUnlock(&s_lock);
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) { tm_prop_light_mode_notify(NULL, mode, 0, 3000); }
#else
    (void)src;
#endif
}

void socket_channel_set_child_lock(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.child_lock = on ? 1 : 0;
    save_u8_debounced(STORE_KEY_CLOCK, s.child_lock);
    OS_MutexUnlock(&s_lock);
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) { tm_prop_child_lock_notify(NULL, on, 0, 3000); }
#else
    (void)src;
#endif
}

void socket_channel_set_remote(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.remote_enable = on ? 1 : 0;
    save_u8_debounced(STORE_KEY_REMOTE, s.remote_enable);
    OS_MutexUnlock(&s_lock);
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) { tm_prop_remote_enable_notify(NULL, on, 0, 3000); }
#else
    (void)src;
#endif
}

uint8_t socket_channel_get_relay_status(void){ uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.relay_status; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_channel_get_light_mode(void) { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.light_mode; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_channel_get_child_lock(void) { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.child_lock; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_channel_get_remote(void)     { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.remote_enable; OS_MutexUnlock(&s_lock); return v; }

/*===========================================================================*/
/* 周期：本地 UI(按键 + 指示灯 + 错峰补合)                                    */
/*===========================================================================*/
/* 按键功能码 → 动作(借鉴涂鸦 app_elec_button 的 click→func 解耦)。
 * 开关类(1..9)受童锁劫持；复位/童锁解锁不受劫持。 */
static void exec_key_func(uint8_t func)
{
    if ((func >= SOCK_KEY_FUNC_ALL_TOGGLE) && (func <= SOCK_KEY_FUNC_CH8_TOGGLE)) {
        if (socket_channel_get_child_lock()) {
            LOG(LOG_LVL_INFO, "[ch] key func %u hijacked by child lock\r\n", (unsigned)func);
            return;
        }
        if (func == SOCK_KEY_FUNC_ALL_TOGGLE) {
            socket_channel_set_switch(!socket_channel_get_switch(), SOCK_SRC_LOCAL);
        } else {
            uint8_t ch = (uint8_t)(func - SOCK_KEY_FUNC_CH1_TOGGLE + 1u);
            socket_channel_set_channel(ch, !socket_channel_get_channel(ch), SOCK_SRC_LOCAL);
        }
        return;
    }
    switch (func) {
    case SOCK_KEY_FUNC_LOCAL_RESET:
        LOG(LOG_LVL_WARN, "[ch] key: reset pairing\r\n");
        hal_system_reset_pairing();
        break;
    case SOCK_KEY_FUNC_CHILD_LOCK_UNLOCK:
        socket_channel_set_child_lock(!socket_channel_get_child_lock(), SOCK_SRC_LOCAL);
        break;
    default:
        break;
    }
}

void socket_channel_ui_tick(uint32_t now_ms)
{
    /* 错峰合闸到期：补合下一通道(总控 ON 时 ch1..chN 顺序延后,防浪涌)。 */
    {
        bool apply = false;
        uint8_t apply_ch = 0;
        OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
        if (s.stagger_active && ((int32_t)(now_ms - s.stagger_deadline) >= 0)) {
            apply_ch = (uint8_t)(s.stagger_next + 1u);
            s.stagger_next++;
            if (s.stagger_next >= SOCK_CH_MAX) {
                s.stagger_active = false;
            } else {
                s.stagger_deadline = now_ms + SOCK_SWITCH_STAGGER_MS;
            }
            apply = true;
        }
        OS_MutexUnlock(&s_lock);
        if (apply) {
            socket_channel_set_channel(apply_ch, true, SOCK_SRC_LOCAL);
        }
    }

    /* 按键事件 → 功能码(来自配置) → 执行。
     * 防呆：计量使能且未校准时按键功能锁定(socket_factory_key_blocked)。 */
    hal_key_evt_t evt = hal_key_poll(now_ms);
    bool key_block = socket_factory_key_blocked();
    switch (evt) {
    case HAL_KEY_EVT_SHORT_PRESS:
        if (!key_block) { exec_key_func(SOCK_KEY0_FUNC_SHORT); }
        break;
    case HAL_KEY_EVT_MULTI_PRESS:
        if (!key_block) { exec_key_func(SOCK_KEY0_FUNC_MULTI); }
        break;
    case HAL_KEY_EVT_LONG_PRESS:
        if (!key_block) { exec_key_func(SOCK_KEY0_FUNC_LONG); }
        break;
    default: break;
    }

    /* 产测灯效(快闪/常亮/常灭)优先；无产测灯效时走正常指示。 */
    if (!socket_factory_led_tick(now_ms)) {
        hal_led_tick(now_ms, socket_channel_get_switch(), socket_channel_get_light_mode());
    }
}

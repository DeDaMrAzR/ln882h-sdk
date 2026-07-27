/**
 * @file socket_timer.c
 * @brief 定时引擎 实现：倒计时 / 循环 / 随机 / 点动。
 */
#include "socket_timer.h"
#include "socket_app_config.h"
#include "socket_param.h"
#include "socket_clock.h"       /* SNTP 墙钟 */
#include "socket_channel.h"     /* set_channel(定时触发通断) */
#include "socket_proto.h"       /* cycle/random/inching hex 编码 */
#include "usr_onenet_tm_user.h" /* MQTT 上报 */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

typedef struct {
    set_count_down_t   countdown;
    bool               countdown_active;
    uint32_t           countdown_end_ms;
    set_cycle_timer_t  cycle;
    bool               cycle_set;
    bool               cycle_last_on;
    set_random_timer_t random;
    bool               random_set;
    bool               random_last_on;
    bool               random_last_in_window;
    uint16_t           random_last_toggle_min;
    uint32_t           rng_seed;
    uint16_t           timer_last_min;
    set_inching_sw_t   inching;
    bool               inching_set;
} timer_state_t;

static timer_state_t s;
static OS_Mutex_t    s_lock;

/*===========================================================================*/
/* 按 channel_enable 位掩码把使能通道设为 on(经 socket_channel，触发通知)。 */
static void apply_channels_by_mask(uint8_t channel_enable, bool on)
{
    uint8_t i;
    for (i = 0; i < SOCK_CH_MAX; i++) {
        if (channel_enable & (uint8_t)(1u << i)) {
            socket_channel_set_channel((uint8_t)(i + 1u), on, SOCK_SRC_LOCAL);
        }
    }
}

static bool week_bit_valid(uint8_t week, uint8_t weekday)
{
    return (weekday >= 1u) && (weekday <= 7u) && ((week & (1u << (weekday - 1u))) != 0u);
}

/* 调用者持锁。 */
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
                want_on = true;
            } else {
                uint32_t elapsed = (uint32_t)minutes - (uint32_t)s.cycle.start_time;
                uint32_t phase   = elapsed % period;
                want_on = (phase < (uint32_t)s.cycle.on_time);
            }
        }
        if (want_on != s.cycle_last_on) {
            s.cycle_last_on = want_on;
            if (in_window || (s.cycle.channel_enable != 0u)) {
                apply_channels_by_mask(s.cycle.channel_enable, want_on);
                LOG(LOG_LVL_INFO, "[tmr] cycle -> %s (min=%u)\r\n", want_on ? "ON" : "OFF", minutes);
            }
        }
    }

    /* ---- 随机定时(7.4 防盗占空)：窗口内随机翻转通断，强制最小驻留 ---- */
    if (s.random_set) {
        bool in_window = week_bit_valid(s.random.week, weekday)
                      && (minutes >= s.random.start_time) && (minutes <= s.random.end_time);
        if (in_window != s.random_last_in_window) {
            s.random_last_in_window = in_window;
            s.random_last_on = false;
            s.random_last_toggle_min = minutes;
            apply_channels_by_mask(s.random.channel_enable, false);
            LOG(LOG_LVL_INFO, "[tmr] random window %s\r\n", in_window ? "enter" : "exit");
        }
        if (in_window) {
            uint16_t since = (uint16_t)(minutes - s.random_last_toggle_min);
            if (since >= SOCK_RANDOM_MIN_DWELL_MIN) {
                s.rng_seed = s.rng_seed * 1103515245u + 12345u;
                if (((s.rng_seed >> 16u) & 0xFFu) < (256u / SOCK_RANDOM_TOGGLE_PROB)) {
                    s.random_last_on = !s.random_last_on;
                    s.random_last_toggle_min = minutes;
                    apply_channels_by_mask(s.random.channel_enable, s.random_last_on);
                    LOG(LOG_LVL_INFO, "[tmr] random -> %s (min=%u)\r\n", s.random_last_on ? "ON" : "OFF", minutes);
                }
            }
        }
    }
}

/*===========================================================================*/
void socket_timer_init(void)
{
    OS_MutexCreate(&s_lock);
    memset(&s, 0, sizeof(s));
    s.rng_seed = (uint32_t)OS_GetTicks() | 0x80000000u;   /* 非零种子 */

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
    LOG(LOG_LVL_INFO, "[tmr] init: cycle=%d random=%d inching=%d\r\n",
        (int)s.cycle_set, (int)s.random_set, (int)s.inching_set);
}

/*===========================================================================*/
/* 倒计时                                                                     */
/*===========================================================================*/
void socket_timer_set_countdown(const set_count_down_t *cd, sock_src_t src)
{
    uint32_t dur_ms;
    if (cd == NULL) { return; }
    dur_ms = ((uint32_t)cd->hours * 3600u + (uint32_t)cd->minutes * 60u + (uint32_t)cd->seconds) * 1000u;
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.countdown = *cd;
    s.countdown_active = (dur_ms > 0);
    s.countdown_end_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS) + dur_ms;
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[tmr] countdown set: ch_en=0x%02X action=%d %02u:%02u:%02u (src=%d)\r\n",
        cd->channel_enable, (int)cd->action, cd->hours, cd->minutes, cd->seconds, (int)src);
}

bool socket_timer_get_countdown_remaining(set_count_down_t *out)
{
    bool active;
    if (out == NULL) { return false; }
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

/*===========================================================================*/
/* 循环 / 随机 / 点动                                                         */
/*===========================================================================*/
void socket_timer_set_cycle(const set_cycle_timer_t *c, sock_src_t src)
{
    if (c == NULL) { return; }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.cycle = *c;
    s.cycle_set = true;
    s.cycle_last_on = false;
    param_set_blob(STORE_KEY_CYCLE, c, sizeof(*c));
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[tmr] cycle timer set (src=%d)\r\n", (int)src);
    if (src != SOCK_SRC_MQTT) {
        tm_prop_cycle_timer_notify(NULL, socket_proto_cycle_to_hex(), 0, 3000);
    }
}

void socket_timer_get_cycle(set_cycle_timer_t *out)
{
    if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.cycle; OS_MutexUnlock(&s_lock); }
}

void socket_timer_set_random(const set_random_timer_t *r, sock_src_t src)
{
    if (r == NULL) { return; }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.random = *r;
    s.random_set = true;
    s.random_last_on = false;
    param_set_blob(STORE_KEY_RANDOM, r, sizeof(*r));
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[tmr] random timer set (src=%d)\r\n", (int)src);
    if (src != SOCK_SRC_MQTT) {
        tm_prop_random_timer_notify(NULL, socket_proto_random_to_hex(), 0, 3000);
    }
}

void socket_timer_get_random(set_random_timer_t *out)
{
    if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.random; OS_MutexUnlock(&s_lock); }
}

void socket_timer_set_inching(const set_inching_sw_t *i, sock_src_t src)
{
    if (i == NULL) { return; }
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.inching = *i;
    s.inching_set = true;
    param_set_blob(STORE_KEY_INCHING, i, sizeof(*i));
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[tmr] inching set: ch_en=0x%02X inch=%u (src=%d)\r\n",
        i->channel_enable, i->inch_time, (int)src);
    if (src != SOCK_SRC_MQTT) {
        tm_prop_switch_inching_notify(NULL, socket_proto_inching_to_hex(), 0, 3000);
    }
    /* 点动执行需按键触发(无实体键)，此处仅存参+上报。 */
}

void socket_timer_get_inching(set_inching_sw_t *out)
{
    if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.inching; OS_MutexUnlock(&s_lock); }
}

/*===========================================================================*/
/* 周期：定时引擎                                                             */
/*===========================================================================*/
void socket_timer_tick(uint32_t now_ms)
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
        LOG(LOG_LVL_INFO, "[tmr] countdown expire -> ch_en=0x%02X %s\r\n", cd.channel_enable, on ? "ON" : "OFF");
        apply_channels_by_mask(cd.channel_enable, on);
    }

    /* 循环/随机：每分钟评估一次，依赖 SNTP 墙钟 */
    if (socket_clock_synced()) {
        uint16_t minutes = socket_clock_minutes_of_day();
        uint8_t  weekday = socket_clock_weekday();
        OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
        if (minutes != s.timer_last_min) {
            s.timer_last_min = minutes;
            eval_cycle_random_locked(minutes, weekday);
        }
        OS_MutexUnlock(&s_lock);
    }
}

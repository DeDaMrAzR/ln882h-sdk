/**
 * @file socket_timer.c
 * @brief 定时引擎 实现：标准定时(DP44) / 倒计时 / 循环 / 随机 / 点动。
 *
 * 标准定时(《timer_dp_protocol_v1.0.1.md》第 7 节)：
 *   - 全量覆盖：物模型 timer 属性 = base64(N×9B)，""=清空；
 *   - 每点 [id][ctrl: bit0=valid bit1=op(0关/1开) bit4~7=ch(0=通道1)][hour][min]
 *     [loop: 0=单次(date 生效) / 星期位图 bit0=周日..bit6=周六][year BE][mon][day]；
 *   - 逐点校验：非法点(hour/min/日期/通道越界、id=0/重复)跳过并打日志；
 *     单次定时日期(或当天时刻)已过 → 保留该点但 valid=0；
 *   - 触发：到点亮/灭对应通道(经 socket_channel，通知 BLE+MQTT)；单次触发后
 *     valid=0 并上报；处理完成后上报"实际生效列表"供面板对账；
 *   - 持久化 KV(STORE_KEY_TM_TASK)，重启恢复；MQTT 上线/重连后全量上报。
 * 倒计时/循环/随机/点动：旧 BLE 单点结构(protocol_gen)，SOCK_TIMER_*_EN 裁剪。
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
#include "mbedtls/base64.h"

#include <string.h>

/*===========================================================================*/
/* 状态                                                                       */
/*===========================================================================*/
#if SOCK_TIMER_STANDARD_EN
/* 线上/KB 格式(9B/点，year 大端)。 */
#pragma pack(1)
typedef struct {
    uint8_t   id;      /* 定时点 ID(列表内唯一, 0 保留) */
    uint8_t   ctrl;    /* bit0=valid bit1=op(0=关/1=开) bit2~3=保留 bit4~7=ch(0=通道1) */
    uint8_t   hour;    /* 0~23 */
    uint8_t   min;     /* 0~59 */
    uint8_t   loop;    /* 0x00=单次(date 生效) / 星期位图 bit0=周日..bit6=周六 */
    uint16_t  year;    /* 大端，单次时有效 */
    uint8_t   mon;     /* 1~12，单次时有效 */
    uint8_t   day;     /* 1~31，单次时有效 */
} task_wire_t;
#pragma pack()

/* 运行态(含 last_fire 防重复触发，不进 KV)。 */
typedef struct {
    uint8_t   id;
    uint8_t   valid;
    uint8_t   op;      /* 0=关 1=开 */
    uint8_t   ch;      /* 0 基通道索引 */
    uint8_t   hour;
    uint8_t   min;
    uint8_t   loop;
    uint16_t  year;    /* 主机序 */
    uint8_t   mon;
    uint8_t   day;
    uint32_t  last_fire;   /* 上次触发的绝对分钟数(unix 本地分钟) */
} task_rt_t;
#endif /* SOCK_TIMER_STANDARD_EN */

typedef struct {
#if SOCK_TIMER_STANDARD_EN
    task_rt_t          task[SOCK_TIMER_TASK_MAX];
    uint8_t            task_cnt;
    bool               cloud_dirty;  /* 表变更未同步到云端(变更时断线/发布失败)，tick 每分钟重试 */
#endif
    uint16_t           timer_last_min;
#if SOCK_TIMER_COUNTDOWN_EN
    set_count_down_t   countdown;
    bool               countdown_active;
    uint32_t           countdown_end_ms;
#endif
#if SOCK_TIMER_CYCLE_EN
    set_cycle_timer_t  cycle;
    bool               cycle_set;
    bool               cycle_last_on;
#endif
#if SOCK_TIMER_RANDOM_EN
    set_random_timer_t random;
    bool               random_set;
    bool               random_last_on;
    bool               random_last_in_window;
    uint16_t           random_last_toggle_min;
    uint32_t           rng_seed;
#endif
#if SOCK_TIMER_INCHING_EN
    set_inching_sw_t   inching;
    bool               inching_set;
#endif
} timer_state_t;

static timer_state_t s;
static OS_Mutex_t    s_lock;

/*===========================================================================*/
/* 按 channel_enable 位掩码把使能通道设为 on(经 socket_channel，触发通知)。 */
#if SOCK_TIMER_COUNTDOWN_EN || SOCK_TIMER_CYCLE_EN || SOCK_TIMER_RANDOM_EN
static void apply_channels_by_mask(uint8_t channel_enable, bool on)
{
    uint8_t i;
    for (i = 0; i < SOCK_CH_MAX; i++) {
        if (channel_enable & (uint8_t)(1u << i)) {
            socket_channel_set_channel((uint8_t)(i + 1u), on, SOCK_SRC_LOCAL);
        }
    }
}
#endif

#if SOCK_TIMER_CYCLE_EN || SOCK_TIMER_RANDOM_EN
static bool week_bit_valid(uint8_t week, uint8_t weekday)
{
    return (weekday >= 1u) && (weekday <= 7u) && ((week & (1u << (weekday - 1u))) != 0u);
}
#endif

/*===========================================================================*/
/* 标准定时：辅助                                                              */
/*===========================================================================*/
#if SOCK_TIMER_STANDARD_EN
/* 线上字节 → 运行态(year 大端→主机序)。 */
static void task_wire_to_rt(const task_wire_t *w, task_rt_t *p)
{
    p->id   = w->id;
    p->valid = (uint8_t)(w->ctrl & 0x01u);
    p->op    = (uint8_t)((w->ctrl >> 1) & 0x01u);
    p->ch    = (uint8_t)((w->ctrl >> 4) & 0x0Fu);
    p->hour  = w->hour;
    p->min   = w->min;
    p->loop  = w->loop;
    p->year  = (uint16_t)(((uint16_t)w->year << 8) | ((uint16_t)w->year >> 8)); /* BE→HE */
    p->mon   = w->mon;
    p->day   = w->day;
    p->last_fire = 0u;
}

/* 运行态 → 线上字节。 */
static void task_rt_to_wire(const task_rt_t *p, task_wire_t *w)
{
    w->id   = p->id;
    w->ctrl = (uint8_t)((p->valid & 0x01u) | ((p->op & 0x01u) << 1) | ((p->ch & 0x0Fu) << 4));
    w->hour = p->hour;
    w->min  = p->min;
    w->loop = p->loop;
    w->year = (uint16_t)(((uint16_t)p->year << 8) | ((uint16_t)p->year >> 8)); /* HE→BE */
    w->mon  = p->mon;
    w->day  = p->day;
}

static const uint8_t s_mdays[12] = { 31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u };

static uint8_t task_days_in_month(uint16_t y, uint8_t m)
{
    bool leap = ((y % 4u == 0u) && (y % 100u != 0u)) || (y % 400u == 0u);
    if ((m == 2u) && leap) {
        return 29u;
    }
    return s_mdays[m - 1u];
}

/* 逐点字段校验(id/时刻/通道/单次日期)。返回 false=非法点(跳过)。 */
static bool task_fields_legal(const task_wire_t *w)
{
    if (w->id == 0u) {
        return false;                       /* id 0 保留 */
    }
    if ((w->hour > 23u) || (w->min > 59u)) {
        return false;
    }
    if ((w->ctrl >> 4) >= (uint8_t)SOCK_CH_MAX) {
        return false;                       /* 通道索引越界(本机通道数) */
    }
    if (((w->ctrl >> 1) & 0x3u) > 1u) {
        return false;                       /* bit2~3 保留位须为 0 */
    }
    if (w->loop == 0u) {                    /* 单次：日期须合法 */
        uint16_t y = (uint16_t)(((uint16_t)w->year << 8) | ((uint16_t)w->year >> 8));
        if ((y < 2000u) || (y > 2099u)) {
            return false;
        }
        if ((w->mon < 1u) || (w->mon > 12u) || (w->day < 1u)) {
            return false;
        }
        if (w->day > task_days_in_month(y, w->mon)) {
            return false;
        }
    }
    return true;
}

/* 天数(1970-01-01 起) → 公历年月日(Hinnant civil_from_days)。 */
static void civil_from_days(int32_t z, uint16_t *y, uint8_t *m, uint8_t *d)
{
    int32_t era, yy;
    uint32_t doe, yoe, doy, mp;
    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (uint32_t)(z - era * 146097);
    yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    yy  = (int32_t)yoe + era * 400;
    doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    mp  = (5u * doy + 2u) / 153u;
    *d  = (uint8_t)(doy - (153u * mp + 2u) / 5u + 1u);
    *m  = (uint8_t)((mp < 10u) ? (mp + 3u) : (mp - 9u));
    *y  = (uint16_t)((*m <= 2u) ? (uint16_t)(yy + 1) : (uint16_t)yy);
}

/* 单次定时是否已过(日期早于今天，或当天且时刻已过)。 */
static bool task_single_past(const task_rt_t *p, uint16_t y, uint8_t mo, uint8_t d,
                             uint16_t minutes)
{
    if ((p->year != y) || (p->mon != mo) || (p->day != d)) {
        if (p->year != y) { return p->year < y; }
        if (p->mon != mo) { return p->mon < mo; }
        return p->day < d;
    }
    return ((uint16_t)(p->hour * 60u + p->min) < minutes);
}

/* 星期位图匹配：loop bit0=周日..bit6=周六；weekday 1=周一..7=周日 → bit=(weekday%7)。 */
static bool task_week_match(uint8_t loop, uint8_t weekday)
{
    return ((loop >> (weekday % 7u)) & 0x01u) != 0u;
}

/* KV 持久化(调用者持锁)。 */
static void task_persist_locked(void)
{
    task_wire_t wire[SOCK_TIMER_TASK_MAX];
    uint8_t i;
    for (i = 0; i < s.task_cnt; i++) {
        task_rt_to_wire(&s.task[i], &wire[i]);
    }
    if (s.task_cnt == 0u) {
        store_del(STORE_KEY_TM_TASK);
    } else {
        param_set_blob(STORE_KEY_TM_TASK, wire, (size_t)s.task_cnt * sizeof(task_wire_t));
    }
}
#endif /* SOCK_TIMER_STANDARD_EN */

/*===========================================================================*/
/* 标准定时：对外接口                                                          */
/*===========================================================================*/
#if SOCK_TIMER_STANDARD_EN
static void task_try_cloud_sync(bool force);   /* 定义见 task_b64 之后 */

void socket_timer_task_set(const uint8_t *raw, uint16_t len, sock_src_t src)
{
    uint8_t  n = 0u, i, skipped = 0u, expired = 0u;
    bool     synced;
    uint32_t abs_min = 0u;
    uint16_t y = 0u, minutes = 0u;
    uint8_t  mo = 0u, d = 0u;

    if ((raw == NULL) || (len == 0u)) {
        socket_timer_task_clear(src);
        return;
    }
    if ((len % 9u) != 0u) {
        LOG(LOG_LVL_WARN, "[tmr] task set rejected: len %u not N*9\r\n", (unsigned)len);
        return;                              /* 整体非法，保持原表 */
    }

    synced = (socket_clock_synced() != 0);
    if (synced) {
        uint32_t now_s = socket_clock_now();
        abs_min = now_s / 60u;
        minutes = socket_clock_minutes_of_day();
        civil_from_days((int32_t)(now_s / 86400u), &y, &mo, &d);
    }

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    for (i = 0u; (i < (uint8_t)(len / 9u)) && (n < SOCK_TIMER_TASK_MAX); i++) {
        const task_wire_t *w = (const task_wire_t *)&raw[i * 9u];
        task_rt_t *p = &s.task[n];
        uint8_t k;
        if (!task_fields_legal(w)) {
            skipped++;
            LOG(LOG_LVL_WARN, "[tmr] task point %u dropped (illegal fields, id=%u)\r\n",
                (unsigned)i, (unsigned)w->id);
            continue;
        }
        for (k = 0u; k < n; k++) {           /* 列表内 id 查重 */
            if (s.task[k].id == w->id) { break; }
        }
        if (k < n) {
            skipped++;
            LOG(LOG_LVL_WARN, "[tmr] task point %u dropped (dup id=%u)\r\n",
                (unsigned)i, (unsigned)w->id);
            continue;
        }
        task_wire_to_rt(w, p);
        p->last_fire = synced ? abs_min : 0u;
        if (synced && (p->loop == 0u) && task_single_past(p, y, mo, d, minutes)) {
            p->valid = 0u;                   /* 单次已过：保留该点但失效 */
            expired++;
        }
        n++;
    }
    if (i < (uint8_t)(len / 9u)) {
        skipped = (uint8_t)(skipped + (uint8_t)((len / 9u) - i));   /* 超出上限丢弃 */
    }
    s.task_cnt = n;
    task_persist_locked();
    OS_MutexUnlock(&s_lock);

    /* 诊断：含时钟状态(标准定时依赖 SNTP；未同步则引擎挂起不触发)。 */
    if (synced) {
        LOG(LOG_LVL_INFO, "[tmr] task set: %u pts (skip %u, expire %u, src=%d) clock=SYNCED %02u:%02u\r\n",
            (unsigned)n, (unsigned)skipped, (unsigned)expired, (int)src,
            (unsigned)(minutes / 60u), (unsigned)(minutes % 60u));
    } else {
        LOG(LOG_LVL_WARN, "[tmr] task set: %u pts (skip %u, expire %u, src=%d) clock=UNSYNCED(will arm after NTP)\r\n",
            (unsigned)n, (unsigned)skipped, (unsigned)expired, (int)src);
    }
    task_try_cloud_sync(true);   /* 回显+生效列表对账(断线/失败置脏，tick 重试) */
}

void socket_timer_task_clear(sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.task_cnt = 0u;
    store_del(STORE_KEY_TM_TASK);
    OS_MutexUnlock(&s_lock);
    LOG(LOG_LVL_INFO, "[tmr] task clear (src=%d)\r\n", (int)src);
    task_try_cloud_sync(true);
}

const char *socket_timer_task_b64(void)
{
    /* 20×9B=180B → base64 240 字符(含填充)。 */
    static char b64[((SOCK_TIMER_TASK_MAX * 9u + 2u) / 3u) * 4u + 1u];
    task_wire_t wire[SOCK_TIMER_TASK_MAX];
    uint8_t i;

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    for (i = 0; i < s.task_cnt; i++) {
        task_rt_to_wire(&s.task[i], &wire[i]);
    }
    i = s.task_cnt;
    OS_MutexUnlock(&s_lock);

    b64[0] = '\0';
    if (i > 0u) {
        size_t olen = 0u;
        /* dlen 需含结尾 NUL：180B → 240 字符 + NUL = 241 = sizeof(b64)。 */
        if (mbedtls_base64_encode((uint8_t *)b64, sizeof(b64), &olen,
                                  (const uint8_t *)wire, (size_t)i * sizeof(task_wire_t)) != 0) {
            b64[0] = '\0';
        }
    }
    return b64;
}
#endif /* SOCK_TIMER_STANDARD_EN */

#if SOCK_TIMER_STANDARD_EN
/* 向云端同步定时表(单次触发失效/过期失效/下发回显/上线重连 都走这里)。
 * MQTT 未连或发布失败 → cloud_dirty 置位，tick 每分钟重试直至成功，
 * 保证"单次执行完/上电已过期"后的状态最终一定同步到云端。 */
static void task_try_cloud_sync(bool force)
{
    if (!force && !s.cloud_dirty) {
        return;
    }
    if (onenet_is_connected() == 0) {
        s.cloud_dirty = true;                       /* 离线：等上线钩子/周期重试 */
        return;
    }
    if (tm_prop_timer_notify(NULL, socket_timer_task_b64(), 0, 3000) == 0) {
        s.cloud_dirty = false;
    } else {
        s.cloud_dirty = true;
    }
}

void socket_timer_on_mqtt_online(void)
{
    /* 上线/重连后全量上报(无点时上报 "")。 */
    task_try_cloud_sync(true);
}
#else
void socket_timer_on_mqtt_online(void) { }
#endif /* SOCK_TIMER_STANDARD_EN */

/*===========================================================================*/
/* 标准定时：引擎(调用者持锁；触发放到 pending 数组，锁外执行)                  */
/*===========================================================================*/
#if SOCK_TIMER_STANDARD_EN
static void eval_task_locked(uint8_t *pend_n, uint8_t *pend_ch, bool *pend_on, bool *changed)
{
    uint8_t i;
    uint32_t now_s = socket_clock_now();
    uint32_t abs_min = now_s / 60u;
    uint16_t minutes = socket_clock_minutes_of_day();
    uint8_t  weekday = socket_clock_weekday();
    uint16_t y;
    uint8_t  mo, d;

    civil_from_days((int32_t)(now_s / 86400u), &y, &mo, &d);

    for (i = 0u; i < s.task_cnt; i++) {
        task_rt_t *p = &s.task[i];
        uint16_t p_min;
        bool day_match;
        if (p->valid == 0u) {
            continue;
        }
        p_min = (uint16_t)(p->hour * 60u + p->min);
        if (p->loop != 0u) {
            day_match = (weekday >= 1u) && (weekday <= 7u) && task_week_match(p->loop, weekday);
        } else {
            day_match = ((p->year == y) && (p->mon == mo) && (p->day == d));
            if (!day_match && task_single_past(p, y, mo, d, minutes)) {
                p->valid = 0u;               /* 恢复后发现单次已过 → 失效 */
                *changed = true;
                continue;
            }
        }
        if (day_match && (p_min == minutes) && (abs_min > p->last_fire) && (*pend_n < SOCK_TIMER_TASK_MAX)) {
            p->last_fire = abs_min;
            pend_ch[*pend_n] = (uint8_t)(p->ch + 1u);
            pend_on[*pend_n] = (p->op != 0u);
            (*pend_n)++;
            LOG(LOG_LVL_INFO, "[tmr] task %u fire: ch%u %s\r\n",
                (unsigned)p->id, (unsigned)(p->ch + 1u), (p->op != 0u) ? "ON" : "OFF");
            if (p->loop == 0u) {             /* 单次触发后失效 */
                p->valid = 0u;
                *changed = true;
            }
        }
    }
}
#endif /* SOCK_TIMER_STANDARD_EN */

/*===========================================================================*/
/* 循环 / 随机(旧实现，调用者持锁)                                             */
/*===========================================================================*/
#if SOCK_TIMER_CYCLE_EN || SOCK_TIMER_RANDOM_EN
static void eval_cycle_random_locked(uint16_t minutes, uint8_t weekday)
{
    /* ---- 循环定时(7.4)：窗口内按 on_time/off_time 交替通断 ---- */
#if SOCK_TIMER_CYCLE_EN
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
#endif /* SOCK_TIMER_CYCLE_EN */

    /* ---- 随机定时(7.4 防盗占空)：窗口内随机翻转通断，强制最小驻留 ---- */
#if SOCK_TIMER_RANDOM_EN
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
#endif /* SOCK_TIMER_RANDOM_EN */
}
#endif /* SOCK_TIMER_CYCLE_EN || SOCK_TIMER_RANDOM_EN */

/*===========================================================================*/
void socket_timer_init(void)
{
    OS_MutexCreate(&s_lock);
    memset(&s, 0, sizeof(s));
#if SOCK_TIMER_RANDOM_EN
    s.rng_seed = (uint32_t)OS_GetTicks() | 0x80000000u;   /* 非零种子 */
#endif

#if SOCK_TIMER_STANDARD_EN
    /* 标准定时：恢复 KV(逐点再校验，非法点丢弃/过期单次失效后回写)。 */
    {
        uint8_t buf[SOCK_TIMER_TASK_MAX * 9u];
        int len = param_get_blob(STORE_KEY_TM_TASK, buf, sizeof(buf));
        if ((len > 0) && (((uint16_t)len % 9u) == 0u)) {
            uint8_t cnt = 0u, i, dropped = 0u;
            OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
            for (i = 0u; i < (uint8_t)(len / 9); i++) {
                const task_wire_t *w = (const task_wire_t *)&buf[i * 9u];
                task_rt_t *p = &s.task[cnt];
                uint8_t k;
                if (!task_fields_legal(w)) { dropped++; continue; }
                for (k = 0u; k < cnt; k++) {
                    if (s.task[k].id == w->id) { break; }
                }
                if (k < cnt) { dropped++; continue; }
                task_wire_to_rt(w, p);
                cnt++;
            }
            s.task_cnt = cnt;
            if ((dropped > 0u) || (cnt != (uint8_t)(len / 9))) {
                task_persist_locked();      /* 回写规范化后的表 */
            }
            OS_MutexUnlock(&s_lock);
            LOG(LOG_LVL_INFO, "[tmr] task restore: %u pts (dropped %u)\r\n",
                (unsigned)cnt, (unsigned)dropped);
        }
    }
#endif /* SOCK_TIMER_STANDARD_EN */

    /* 载入旧定时参数(仅恢复参数，倒计时不恢复) */
#if SOCK_TIMER_CYCLE_EN
    if (param_get_blob(STORE_KEY_CYCLE, &s.cycle, sizeof(s.cycle)) == (int)sizeof(s.cycle)) {
        s.cycle_set = true;
    }
#endif
#if SOCK_TIMER_RANDOM_EN
    if (param_get_blob(STORE_KEY_RANDOM, &s.random, sizeof(s.random)) == (int)sizeof(s.random)) {
        s.random_set = true;
    }
#endif
#if SOCK_TIMER_INCHING_EN
    if (param_get_blob(STORE_KEY_INCHING, &s.inching, sizeof(s.inching)) == (int)sizeof(s.inching)) {
        s.inching_set = true;
    }
#endif
#if SOCK_TIMER_STANDARD_EN
    LOG(LOG_LVL_INFO, "[tmr] init: task=%u pts\r\n", (unsigned)s.task_cnt);
#endif
#if SOCK_TIMER_CYCLE_EN
    LOG(LOG_LVL_INFO, "[tmr] init: cycle=%d\r\n", (int)s.cycle_set);
#endif
#if SOCK_TIMER_RANDOM_EN
    LOG(LOG_LVL_INFO, "[tmr] init: random=%d\r\n", (int)s.random_set);
#endif
#if SOCK_TIMER_INCHING_EN
    LOG(LOG_LVL_INFO, "[tmr] init: inching=%d\r\n", (int)s.inching_set);
#endif
}

/*===========================================================================*/
/* 倒计时                                                                     */
/*===========================================================================*/
#if SOCK_TIMER_COUNTDOWN_EN
void socket_timer_set_countdown(const set_count_down_t *cd, sock_src_t src)
{
    uint32_t dur_ms;
    if (cd == NULL) { return; }
    dur_ms = ((uint32_t)cd->hours * 3600u + (uint32_t)cd->minutes * 60u + (uint32_t)cd->seconds) * 1000u;
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.countdown = *cd;
    s.countdown_active = (dur_ms > 0u);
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
#endif /* SOCK_TIMER_COUNTDOWN_EN */

/*===========================================================================*/
/* 循环 / 随机 / 点动                                                         */
/*===========================================================================*/
#if SOCK_TIMER_CYCLE_EN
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
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) {
        tm_prop_cycle_timer_notify(NULL, socket_proto_cycle_to_hex(), 0, 3000);
    }
#endif
}

void socket_timer_get_cycle(set_cycle_timer_t *out)
{
    if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.cycle; OS_MutexUnlock(&s_lock); }
}
#endif /* SOCK_TIMER_CYCLE_EN */

#if SOCK_TIMER_RANDOM_EN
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
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) {
        tm_prop_random_timer_notify(NULL, socket_proto_random_to_hex(), 0, 3000);
    }
#endif
}

void socket_timer_get_random(set_random_timer_t *out)
{
    if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.random; OS_MutexUnlock(&s_lock); }
}
#endif /* SOCK_TIMER_RANDOM_EN */

#if SOCK_TIMER_INCHING_EN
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
#if SOCK_TM_LEGACY_EN
    if (src != SOCK_SRC_MQTT) {
        tm_prop_switch_inching_notify(NULL, socket_proto_inching_to_hex(), 0, 3000);
    }
#endif
    /* 点动执行需按键触发(无实体键)，此处仅存参+上报。 */
}

void socket_timer_get_inching(set_inching_sw_t *out)
{
    if (out) { OS_MutexLock(&s_lock, OS_WAIT_FOREVER); *out = s.inching; OS_MutexUnlock(&s_lock); }
}
#endif /* SOCK_TIMER_INCHING_EN */

/*===========================================================================*/
/* 周期：定时引擎                                                             */
/*===========================================================================*/
void socket_timer_tick(uint32_t now_ms)
{
    (void)now_ms;   /* 仅倒计时使用，宏关闭时无引用 */

    /* 倒计时(相对时长，不依赖 SNTP) */
#if SOCK_TIMER_COUNTDOWN_EN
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
#endif /* SOCK_TIMER_COUNTDOWN_EN */

    /* 标准定时/循环/随机：每分钟评估一次，依赖 SNTP 墙钟 */
    if (socket_clock_synced()) {
        uint16_t minutes = socket_clock_minutes_of_day();
#if SOCK_TIMER_CYCLE_EN || SOCK_TIMER_RANDOM_EN
        uint8_t  weekday = socket_clock_weekday();
#endif
#if SOCK_TIMER_STANDARD_EN
        uint8_t  pend_n = 0u;
        uint8_t  pend_ch[SOCK_TIMER_TASK_MAX];
        bool     pend_on[SOCK_TIMER_TASK_MAX];
        bool     changed = false;
        bool     minute_changed = false;
#endif
        OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
        if (minutes != s.timer_last_min) {
            s.timer_last_min = minutes;
#if SOCK_TIMER_STANDARD_EN
            minute_changed = true;
            eval_task_locked(&pend_n, pend_ch, pend_on, &changed);
#endif
#if SOCK_TIMER_CYCLE_EN || SOCK_TIMER_RANDOM_EN
            eval_cycle_random_locked(minutes, weekday);
#endif
        }
#if SOCK_TIMER_STANDARD_EN
        if (changed) {
            task_persist_locked();           /* 触发失效/过期失效后回写 */
        }
#endif
        OS_MutexUnlock(&s_lock);

#if SOCK_TIMER_STANDARD_EN
        {
            uint8_t i;
            for (i = 0u; i < pend_n; i++) {
                socket_channel_set_channel(pend_ch[i], pend_on[i], SOCK_SRC_LOCAL);
            }
            if (changed) {
                task_try_cloud_sync(true);   /* 单次触发失效/过期失效 → 立即同步 */
            } else if (minute_changed) {
                task_try_cloud_sync(false);  /* 每分钟一次：补报断线期间丢失的同步 */
            }
        }
#endif
    }
#if SOCK_TIMER_STANDARD_EN
    else {
        /* 诊断：时钟未同步(NTP 失败)时标准定时引擎整体挂起，每 60s 提醒一条。 */
        static uint32_t s_unsync_warn_ms = 0u;
        if ((s_unsync_warn_ms == 0u) || ((now_ms - s_unsync_warn_ms) >= 60000u)) {
            s_unsync_warn_ms = now_ms;
            LOG(LOG_LVL_WARN, "[tmr] clock not synced, standard timer paused\r\n");
        }
    }
#endif
}

/**
 * @file socket_meter.c
 * @brief 计量采集 + 上报 + 过充 + 故障 实现。
 */
#include "socket_meter.h"
#include "socket_app_config.h"
#include "socket_hal.h"         /* hal_meter_read */
#include "socket_energy.h"      /* 电量累计(append 日志) */
#include "socket_channel.h"     /* any_on / set_switch(保护断电) */
#include "socket_param.h"
#include "socket_proto.h"       /* BLE 通知 */
#include "usr_onenet_tm_user.h" /* MQTT 上报 */
#include "onenet.h"

#include "osal/osal.h"
#include "utils/debug/log.h"

#define save_u8_debounced(k, v)   param_set_u8_later((k), (v), PARAM_DEFAULT_DEBOUNCE_MS)

typedef struct {
    float    voltage;
    float    current;
    float    power;
    uint8_t  overcharge_enable;
    uint8_t  fault;             /* 当前/最近告警码 0..3 */
    bool     fault_latched;     /* 锁定告警：锁定期禁止开继电器，恢复正常后解锁 */
    uint32_t last_notify_ms;
    uint32_t last_dbg_ms;       /* 5s 计量日志节流 */
    float    last_reported_power;
    uint32_t last_pulse_wh;     /* 上次读到的驱动脉冲电量(BL0937) */
    uint32_t low_power_since_ms;
    uint32_t ov_curr_since_ms;
    uint32_t ov_vol_since_ms;
    uint32_t ov_pwr_since_ms;
    uint32_t ls_vol_since_ms;
#if SOCK_FAULT_EN
    uint32_t fault_recover_since_ms;   /* 恢复判定去抖起点 */
#endif
} meter_state_t;

static meter_state_t s;
static OS_Mutex_t    s_lock;

/*===========================================================================*/
/* 量化到两位小数(平台物模型 step=0.01)。必须在 double 域做：
 * float 238.9f 本身就存不准，(double)float 会展开成 238.89999389648438，
 * 平台按 value/step 是否为整数校验 → 报 2254 "float not conform step"。
 * 先取整百分位再除回，用 tm_data_set_double 直接以 double 上报。 */
static double meter_q2(double x)
{
    return (double)(int32_t)(x * 100.0 + 0.5) / 100.0;
}

static void post_meter_mqtt(float v, float i, float p, float e)
{
    void *res = tm_data_create();
    if (res == NULL) {
        return;
    }

    tm_data_set_double(res, "Voltage",           meter_q2(v), 0);
    tm_data_set_double(res, "Current",           meter_q2(i), 0);
    tm_data_set_double(res, "Power",             meter_q2(p), 0);
    tm_data_set_double(res, "PowerConsumption",  meter_q2(e), 0);
    tm_post_property(res, 3000);   /* res 在内部释放 */
}

#if SOCK_FAULT_EN
/* 单路故障去抖：over=当前是否越限。返回是否已持续越限达去抖时长。 */
static bool fault_chan_sustained(bool over, uint32_t now_ms, uint32_t *since_ms)
{
    if (over) {
        if (*since_ms == 0u) {
            *since_ms = now_ms;
        }
        return ((now_ms - *since_ms) >= SOCK_FAULT_DEBOUNCE_MS);
    }
    *since_ms = 0u;
    return false;
}
#endif /* SOCK_FAULT_EN */

/*===========================================================================*/
void socket_meter_init(void)
{
    OS_MutexCreate(&s_lock);
    memset(&s, 0, sizeof(s));

    hal_meter_init();   /* 计量芯片(GPIO/定时器/UART + KV 校准系数) */

    uint8_t v8 = 0;
    param_get_u8(STORE_KEY_OVRCHG, &v8, 0);
    s.overcharge_enable = v8;

    energy_init();
    s.last_notify_ms = (uint32_t)(OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS);

    LOG(LOG_LVL_INFO, "[meter] init: energy=%.3f kWh\r\n", (double)energy_get_kwh());
}

void socket_meter_tick(uint32_t now_ms)
{
    float v, i, p;
    bool do_notify = false;
    bool overcharge_cut = false;
#if SOCK_FAULT_EN
    bool fault_trigger = false;
    bool fault_recovered = false;
    uint8_t fault_code = 0;
#endif

    hal_meter_read(&v, &i, &p);

    /* 每 5s 打印一次计量数据(定点格式，不依赖浮点 printf)。 */
    if ((now_ms - s.last_dbg_ms) >= 5000u) {
        int32_t vx = (int32_t)(v * 10.0f + 0.5f);
        int32_t ix = (int32_t)(i * 1000.0f + 0.5f);
        int32_t px = (int32_t)(p * 10.0f + 0.5f);
        int32_t ex = (int32_t)(socket_meter_get_energy() * 100.0f + 0.5f);
        s.last_dbg_ms = now_ms;
        LOG(LOG_LVL_INFO, "[meter] v=%d.%dV i=%d.%03dA p=%d.%dW e=%d.%02dkWh\r\n",
            (int)(vx / 10), (int)(vx % 10),
            (int)(ix / 1000), (int)(ix % 1000),
            (int)(px / 10), (int)(px % 10),
            (int)(ex / 100), (int)(ex % 100));
    }

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    {
        s.voltage = v;
        s.current = i;
        s.power = p;

        /* 上报策略(7.5)：周期上报 OR 变化量触发(受最小间隔地板约束)。 */
        {
            bool periodic = ((now_ms - s.last_notify_ms) >= SOCK_METER_REPORT_PERIOD_MS);
            bool delta = false;
            if (!periodic) {
                float ref   = s.last_reported_power;
                float adiff = (p > ref) ? (p - ref) : (ref - p);
                float thr   = SOCK_METER_REPORT_DELTA_W
                            + SOCK_METER_REPORT_DELTA_PCT * ((ref > 0.0f) ? ref : 0.0f);
                delta = (adiff >= thr);
            }
            if (periodic || (delta && ((now_ms - s.last_notify_ms) >= SOCK_METER_REPORT_MIN_MS))) {
                do_notify = true;
                s.last_notify_ms = now_ms;
                s.last_reported_power = p;
            }
        }

        /* 过充看护(7.8)：带载时功率低于阈值且持续 → 自动断开。 */
        if (s.overcharge_enable && socket_channel_any_on()) {
            if (p < SOCK_OVERCHARGE_POWER_W) {
                if (s.low_power_since_ms == 0u) {
                    s.low_power_since_ms = now_ms;
                } else if ((now_ms - s.low_power_since_ms) >= SOCK_OVERCHARGE_DUR_MS) {
                    overcharge_cut = true;
                    s.low_power_since_ms = 0u;
                }
            } else {
                s.low_power_since_ms = 0u;
            }
        } else {
            s.low_power_since_ms = 0u;
        }

        /* 故障保护(7.9)：
         * - 触发：带载时越限达去抖时长 → 断电 + 锁定(fault_latched)，只报一次；
         * - 锁定期：任何来源的开继电器请求被 socket_channel 拒绝；检测挂起；
         * - 解锁：电压/电流/功率全部回到正常范围并持续 SOCK_FAULT_RECOVER_MS
         *   → 解除锁定(重新武装检测)，继电器保持 OFF 等待手动再开。 */
#if SOCK_FAULT_EN
        if (!s.fault_latched) {
            if (socket_channel_any_on()) {
                bool sus_curr = fault_chan_sustained((i > SOCK_FAULT_OV_CURR_A), now_ms, &s.ov_curr_since_ms);
                bool sus_vol  = fault_chan_sustained((v > SOCK_FAULT_OV_VOL_V),  now_ms, &s.ov_vol_since_ms);
                bool sus_pwr  = fault_chan_sustained((p > SOCK_FAULT_OV_PWR_W),  now_ms, &s.ov_pwr_since_ms);
                bool sus_ls   = fault_chan_sustained((v < SOCK_FAULT_LS_VOL_V),  now_ms, &s.ls_vol_since_ms);
                if (sus_curr)      { fault_code = 0; fault_trigger = true; }
                else if (sus_vol)  { fault_code = 1; fault_trigger = true; }
                else if (sus_pwr)  { fault_code = 2; fault_trigger = true; }
                else if (sus_ls)   { fault_code = 3; fault_trigger = true; }
                if (fault_trigger) {
                    s.fault = fault_code;
                    s.fault_latched = true;
                    s.fault_recover_since_ms = 0u;
                }
            } else {
                s.ov_curr_since_ms = 0u;
                s.ov_vol_since_ms  = 0u;
                s.ov_pwr_since_ms  = 0u;
                s.ls_vol_since_ms  = 0u;
            }
            s.fault_recover_since_ms = 0u;
        } else {
            /* 锁定期：检测去抖挂起，仅评估恢复正常。 */
            s.ov_curr_since_ms = 0u;
            s.ov_vol_since_ms  = 0u;
            s.ov_pwr_since_ms  = 0u;
            s.ls_vol_since_ms  = 0u;
            {
                bool normal = (v >= SOCK_FAULT_LS_VOL_V) && (v <= SOCK_FAULT_OV_VOL_V)
                           && (i <= SOCK_FAULT_OV_CURR_A) && (p <= SOCK_FAULT_OV_PWR_W);
                if (fault_chan_sustained(normal, now_ms, &s.fault_recover_since_ms)) {
                    s.fault_latched = false;
                    s.fault_recover_since_ms = 0u;
                    fault_recovered = true;
                }
            }
        }
#endif /* SOCK_FAULT_EN */
    }
    OS_MutexUnlock(&s_lock);

    /* 电量累计 + 存盘(append 日志，模块内部门控，不走 KV)。
     * BL0937：用驱动 CF 脉冲计数的电量(对照涂鸦 pf_num)，取增量入账；
     * 其他芯片退回按瞬时功率积分。 */
#if (SOCK_METER_CHIP == SOCK_METER_CHIP_BL0937)
    {
        uint32_t pulse_wh = hal_meter_energy_wh();
        if (pulse_wh != s.last_pulse_wh) {
            energy_add_wh(pulse_wh - s.last_pulse_wh);
            s.last_pulse_wh = pulse_wh;
        }
    }
#else
    energy_acc_power(p, now_ms);
#endif
    energy_flush_tick(now_ms);

    if (do_notify) {
        float eng = socket_meter_get_energy();
        uint16_t cur_u16 = (uint16_t)(i * 100.0f + 0.5f);
        uint16_t vol_u16 = (uint16_t)(v * 100.0f + 0.5f);
        uint16_t pwr_u16 = (uint16_t)(p * 100.0f + 0.5f);
        uint16_t eng_u16 = (uint16_t)(eng * 100.0f + 0.5f);
        socket_proto_notify_meter(cur_u16, vol_u16, pwr_u16, eng_u16);   /* BLE */
        post_meter_mqtt(v, i, p, eng);                                   /* MQTT */
    }

    if (overcharge_cut) {
        LOG(LOG_LVL_WARN, "[meter] overcharge protection: cut power\r\n");
        socket_channel_set_switch(false, SOCK_SRC_LOCAL);   /* 通知 BLE+MQTT */
    }

#if SOCK_FAULT_EN
    if (fault_trigger) {
        LOG(LOG_LVL_ERROR, "[meter] fault %u: cut power (latched)\r\n", (unsigned)fault_code);
        socket_channel_set_switch(false, SOCK_SRC_LOCAL);              /* 保护性断电 */
        socket_proto_notify_fault(fault_code);                         /* BLE 告警(0x5A) */
        tm_prop_Alarm_notify(NULL, fault_code, 0, 3000);               /* MQTT Alarm(0=过流 1=过压 2=欠压 3=过载) */
    }
    if (fault_recovered) {
        /* 已恢复正常：解锁，重新武装故障检测；继电器保持 OFF，等待手动再开。 */
        LOG(LOG_LVL_WARN, "[meter] fault recovered, detection re-armed (relay stays OFF)\r\n");
    }
#endif /* SOCK_FAULT_EN */
}

/*===========================================================================*/
float socket_meter_get_voltage(void) { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.voltage; OS_MutexUnlock(&s_lock); return v; }
float socket_meter_get_current(void) { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.current; OS_MutexUnlock(&s_lock); return v; }
float socket_meter_get_power(void)   { float v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.power;   OS_MutexUnlock(&s_lock); return v; }
float socket_meter_get_energy(void)  { return energy_get_kwh(); }

void socket_meter_set_overcharge(bool on, sock_src_t src)
{
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    s.overcharge_enable = on ? 1 : 0;
    save_u8_debounced(STORE_KEY_OVRCHG, s.overcharge_enable);
    OS_MutexUnlock(&s_lock);
    if (src != SOCK_SRC_MQTT) { tm_prop_overcharge_notify(NULL, on, 0, 3000); }
}

uint8_t socket_meter_get_overcharge(void) { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.overcharge_enable; OS_MutexUnlock(&s_lock); return v; }
uint8_t socket_meter_get_fault(void)      { uint8_t v; OS_MutexLock(&s_lock, OS_WAIT_FOREVER); v = s.fault; OS_MutexUnlock(&s_lock); return v; }

bool socket_meter_fault_blocked(void)
{
#if SOCK_FAULT_EN
    bool blocked;
    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
    blocked = s.fault_latched;
    OS_MutexUnlock(&s_lock);
    return blocked;
#else
    return false;
#endif
}

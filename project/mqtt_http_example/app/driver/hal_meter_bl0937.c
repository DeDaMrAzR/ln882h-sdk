/**
 * @file hal_meter_bl0937.c
 * @brief 计量驱动 —— BL0937/HLW8012(CF/CF1 脉冲频率计量)，移植自涂鸦
 *        tdd_energy_monitor_bl0937_hlw8012.c，适配 LN882H hal_gpio/hal_timer。
 *
 * 选中条件：SOCK_METER_CHIP == SOCK_METER_CHIP_BL0937。
 *
 * 原理：
 *   - CF  = 有功功率脉冲；CF1 = 电压或电流脉冲(由 SEL 电平选择，分时复用)。
 *   - 硬件定时器 1ms 中断驱动采样状态机；CF/CF1 下降沿中断记录脉冲时刻(µs)，
 *     由周期换算有效值：值 = 标准值 × 校准周期 / 实测周期。
 *   - 电压窗口 1s / 电流窗口 5s(小电流自动延至 10s) / 功率窗口 5s(大功率 3s)。
 *
 * 产测校准(hal_meter_calibrate)：标准负载(默认 220.0V/0.392A/86.4W)下实测
 * 三路脉冲周期，持久化到 KV(STORE_KEY_METERCAL)；上电加载，未命中用出厂
 * 参考系数(220V/0.392A/86.4W/1mΩ 采样电阻实测得到)。
 *
 * 电量：CF 脉冲计数折算(对照涂鸦 TDD_ELE_BL0937_E_REF/pf_num)，每个功率窗口
 * 累计 CF 边沿数，满 e_pnum 个脉冲进位 1Wh；累计值由上层 socket_energy 持久化。
 * 内部单位与涂鸦一致：电压 0.1V / 电流 mA / 功率 0.1W / 电量 1Wh。
 */

#include "socket_app_config.h"

#if (SOCK_METER_ENABLE) && (SOCK_METER_CHIP == SOCK_METER_CHIP_BL0937)

#include "socket_hal.h"
#include "socket_param.h"       /* STORE_KEY_METERCAL 持久化 */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

#include "hal/hal_gpio.h"
#include "hal/hal_timer.h"
#include "hal/hal_clock.h"
#include "ln882h.h"

/*===========================================================================*/
/* 采样窗口/参数(对照涂鸦 tdd_energy_monitor_bl0937_hlw8012.c)                 */
/*===========================================================================*/
#define METER_TIM_PERIOD_US         (1000u)          /* 定时器中断周期 1ms */
#define SAMPLE_CACHE_NUMBER         (5u)             /* 周期环形缓存深度 */
#define SINGLE_PERIOD_TRUST_US      (100u * 1000u)   /* 单周期 >100ms 才可信(低频) */

#define VOLTAGE_SAMPLE_DELAY_US     (700u * 1000u)   /* 切电压后的稳定等待 */
#define VOLTAGE_SAMPLE_US           (1000u * 1000u)  /* 电压采样窗口 1s */
#define CURRENT_SAMPLE_DELAY_US     (1000u * 1000u)  /* 切电流后的稳定等待 */
#define CURRENT_SAMPLE_US_DEF       (5u * 1000u * 1000u)   /* 电流采样窗口 */
#define CURRENT_SAMPLE_US_MAX       (10u * 1000u * 1000u)  /* 小电流自动拉长 */
#define POWER_SAMPLE_US             (5u * 1000u * 1000u)   /* 功率采样窗口 */
#define POWER_FAST_SAMPLE_US        (3u * 1000u * 1000u)   /* 大功率快速转换 */

/* 空载阈值：功率低于 3.0W 时电流/功率清零(0.1W 单位)。 */
#define POWER_LOW_LIMIT_X10         (30u)

/* 出厂参考系数：220.0V/0.392A/86.4W、采样电阻 1mΩ 下的脉冲周期(µs)。 */
#define BL0937_V_REF_DEFAULT        (586u)
#define BL0937_I_REF_DEFAULT        (28928u)
#define BL0937_P_REF_DEFAULT        (16929u)

/* 电量脉冲系数(对照涂鸦 TDD_ELE_BL0937_E_REF=2820)：CF 每 1Wh 的脉冲数。
 * 涂鸦为固定值(E_REF×采样电阻规格)，这里由参考工况推导，校准后随 p_period 重算：
 *   e_pnum = 3600J/Wh × 1e6 / (P_std[W] × T_cf[µs]) = 36e9 / (P_std[0.1W] × T[µs])
 * 出厂参考 86.4W/16929µs → 2461 脉冲/Wh。 */
#define BL0937_E_REF_DEFAULT  \
    ((uint32_t)(36000000000ull / ((uint64_t)BL0937_P_REF_DEFAULT * 864u)))

/* 电量累计保护：单窗口脉冲数超过 e_pnum 的 N 倍视为高频毛刺，不计数(对照涂鸦)。 */
#define ENERGY_SINGLE_MAX           (10u)

/* CF1 采样对象 */
typedef enum {
    CF1_SAMPLE_IDLE = 0,
    CF1_SAMPLE_VOLTAGE,
    CF1_SAMPLE_CURRENT,
} cf1_sample_type_t;

/* 脉冲采样缓存(GPIO ISR 与定时器 ISR 共享，volatile) */
typedef struct {
    volatile uint32_t last_time;             /* 上一边沿的扩展 µs 时基(裸计数+ovf×1000) */
    volatile uint32_t period[SAMPLE_CACHE_NUMBER];
    volatile uint32_t edge_count;
    volatile uint32_t actual_sample_us;      /* 本窗口累计采样时长 */
    volatile uint32_t desired_sample_us;     /* 目标窗口时长 */
    volatile uint8_t  convert_flag;
    volatile uint8_t  convert_cnt;           /* 跳变缓冲计数 */
    volatile uint8_t  index;
} pulse_sample_t;

/* 校准系数(持久化结构，magic 防误读) */
typedef struct {
    uint32_t magic;
    uint32_t v_period;   /* 标准电压下的 CF1(电压) 脉冲周期 µs */
    uint32_t i_period;   /* 标准电流下的 CF1(电流) 脉冲周期 µs */
    uint32_t p_period;   /* 标准功率下的 CF 脉冲周期 µs */
    uint32_t e_pnum;     /* CF 每 1Wh 脉冲数(由 p_period 推导) */
} meter_cal_t;

#define METER_CAL_MAGIC   0x4D434C32u   /* "MCL2"(MCL1 无 e_pnum 字段) */

/*===========================================================================*/
/* 运行状态                                                                   */
/*===========================================================================*/
static volatile cf1_sample_type_t s_cf1_type = CF1_SAMPLE_IDLE;
static volatile uint8_t  s_is_cal = 0;         /* 产测校准中(状态机只累计时长) */

static pulse_sample_t s_volt;                  /* CF1=电压 采样 */
static pulse_sample_t s_curr;                  /* CF1=电流 采样 */
static pulse_sample_t s_pow;                   /* CF  功率采样 */

static volatile uint32_t s_volt_x10 = 0;       /* 转换结果：0.1V */
static volatile uint32_t s_curr_ma = 0;        /* mA */
static volatile uint32_t s_pow_x10  = 0;       /* 0.1W */

static volatile uint32_t s_pf_number = 0;      /* CF 脉冲累计(不足 1Wh 的余数) */
static volatile uint32_t s_energy_wh = 0;      /* 本次上电累计电量(Wh，u32 对齐读原子) */

static meter_cal_t s_cal = {
    .magic = METER_CAL_MAGIC,
    .v_period = BL0937_V_REF_DEFAULT,
    .i_period = BL0937_I_REF_DEFAULT,
    .p_period = BL0937_P_REF_DEFAULT,
    .e_pnum   = BL0937_E_REF_DEFAULT,
};

static uint32_t s_std_v_x10 = 2200u;           /* 校准用的标准值(默认 220.0V/0.392A/86.4W) */
static uint32_t s_std_i_ma  = 392u;
static uint32_t s_std_p_x10 = 864u;

/* 管脚(换算后的物理口) */
static uint32_t s_sel_base, s_cf_base, s_cf1_base;
static gpio_pin_t s_sel_pin, s_cf_pin, s_cf1_pin;

/* 定时器基址/中断号(按 SOCK_METER_BL0937_TIMER_ID 选) */
#if   SOCK_METER_BL0937_TIMER_ID == 0u
  #define METER_TIM_BASE   TIMER0_BASE
  #define METER_TIM_IRQn   TIMER0_IRQn
  #define METER_TIM_IRQHandler  TIMER0_IRQHandler
#elif SOCK_METER_BL0937_TIMER_ID == 1u
  #define METER_TIM_BASE   TIMER1_BASE
  #define METER_TIM_IRQn   TIMER1_IRQn
  #define METER_TIM_IRQHandler  TIMER1_IRQHandler
#elif SOCK_METER_BL0937_TIMER_ID == 2u
  #define METER_TIM_BASE   TIMER2_BASE
  #define METER_TIM_IRQn   TIMER2_IRQn
  #define METER_TIM_IRQHandler  TIMER2_IRQHandler
#else
  #error "SOCK_METER_BL0937_TIMER_ID 仅支持 0/1/2 (TIMER3 被 ln_pm 占用)"
#endif

/*===========================================================================*/
/* 底层：µs 时基 + GPIO 中断                                                   */
/*===========================================================================*/
/** 读"扩展 µs 时基"：定时器当前计数(0..999) + 回绕计数拼成 32bit。ISR 上下文调用。 */
static inline uint32_t meter_time_now(uint32_t ovf_cnt)
{
    return hal_tim_get_current_cnt_value(METER_TIM_BASE) + ovf_cnt * METER_TIM_PERIOD_US;
}

/** GPIO ISR 公共路径：按当前 CF1 采样对象记录边沿时刻(扩展 µs 时基)。 */
static void meter_pulse_isr(pulse_sample_t *sd, uint32_t ovf_cnt)
{
    uint32_t cur = meter_time_now(ovf_cnt);

    if (0u == sd->edge_count) {
        /* 首个边沿：无上一时刻，无法算周期 */
        sd->edge_count = 1u;
        sd->last_time = cur;
        sd->actual_sample_us = 0u;
        return;
    }
    sd->edge_count++;

    /* 扩展时基单调递增，直接做差。cur<=last 仅出现在两种情况：
     * 1) 定时器已回绕但 ovf 计数尚未更新的竞争窗口；2) ovf×1000 的 u32 回绕(~71min)。
     * 均丢弃本边沿(对照涂鸦第三分支)，last_time 前移后自愈。 */
    if (cur <= sd->last_time) {
        sd->last_time = cur;
        return;
    }

    sd->period[sd->index] = cur - sd->last_time;
    sd->index = (sd->index + 1u) % SAMPLE_CACHE_NUMBER;
    sd->last_time = cur;
}

/* ovf 计数由定时器 ISR 维护；GPIO ISR 读取时需与定时器 ISR 同步(同优先级不会互相打断) */
static volatile uint32_t s_ovf_pow = 0;
static volatile uint32_t s_ovf_cf1 = 0;

/* 每个端口的中断服务：本端口上注册了 CF/CF1 中的哪个就查哪个(允许同端口)。 */
static void meter_gpio_port_isr(uint32_t port)
{
    if ((s_cf_base == port) && (HAL_SET == hal_gpio_pin_get_it_flag(s_cf_base, s_cf_pin))) {
        hal_gpio_pin_clr_it_flag(s_cf_base, s_cf_pin);
        meter_pulse_isr(&s_pow, s_ovf_pow);
    }
    if ((s_cf1_base == port) && (HAL_SET == hal_gpio_pin_get_it_flag(s_cf1_base, s_cf1_pin))) {
        hal_gpio_pin_clr_it_flag(s_cf1_base, s_cf1_pin);
        if (CF1_SAMPLE_VOLTAGE == s_cf1_type) {
            meter_pulse_isr(&s_volt, s_ovf_cf1);
        } else if (CF1_SAMPLE_CURRENT == s_cf1_type) {
            meter_pulse_isr(&s_curr, s_ovf_cf1);
        }
    }
}

void GPIOA_IRQHandler(void)
{
    meter_gpio_port_isr(GPIOA_BASE);
}

void GPIOB_IRQHandler(void)
{
    meter_gpio_port_isr(GPIOB_BASE);
}

/*===========================================================================*/
/* 周期 → 有效值转换(定时器 ISR 内调用，1ms 一次，开销可控)                     */
/*===========================================================================*/
static uint32_t period_pick(const pulse_sample_t *sd)
{
    uint32_t idx;
    uint32_t period_num;

    if ((sd->edge_count < 2u) || (sd->actual_sample_us < SINGLE_PERIOD_TRUST_US)) {
        return 0u;
    }
    idx = (sd->index > 0u) ? (sd->index - 1u) : (SAMPLE_CACHE_NUMBER - 1u);
    period_num = sd->edge_count - 1u;
    if ((sd->actual_sample_us / period_num > SINGLE_PERIOD_TRUST_US) &&
        (sd->period[idx] > SINGLE_PERIOD_TRUST_US)) {
        return sd->period[idx];                 /* 低频：取最近单周期 */
    }
    return sd->actual_sample_us / period_num;   /* 高频：窗口平均 */
}

/**
 * 值 = 标准值 × 校准周期 / 实测周期。
 * 带"跳变缓冲"：与上次结果偏差 >80% 时多等一个窗口(继电器断开后电流/功率
 * 的拖尾会在下一窗口自然回落，避免误报)。对照涂鸦 convert_cnt 逻辑。
 */
static void pulse_convert(pulse_sample_t *sd, uint32_t std_val,
                          uint32_t cal_period, volatile uint32_t *out)
{
    uint32_t period = period_pick(sd);
    uint32_t cur;

    if (0u == period) {
        *out = 0u;
        return;
    }

    cur = (uint32_t)(((uint64_t)std_val * cal_period) / period);
    if ((*out > 0u) && (sd->convert_cnt < 1u)) {
        uint32_t diff = (*out > cur) ? (*out - cur) : (cur - *out);
        uint32_t base = (*out > cur) ? (*out) : (cur);
        if (((diff * 100u) / base) > 80u) {
            sd->convert_cnt++;
            return;                              /* 偏差过大：本窗口不采纳 */
        }
    }
    *out = cur;
    sd->convert_cnt = 0u;
}

/*===========================================================================*/
/* CF1 采样对象切换(线程/ISR 安全：先关 CF1 中断再操作)                          */
/*===========================================================================*/
static void cf1_mode_sel(cf1_sample_type_t type)
{
    uint32_t base = (s_cf1_base == GPIOA_BASE) ? GPIOA_IRQn : GPIOB_IRQn;
    pulse_sample_t *sd = (CF1_SAMPLE_VOLTAGE == type) ? &s_volt : &s_curr;
    uint32_t keep_cnt = sd->convert_cnt;

    NVIC_DisableIRQ(base);
    hal_gpio_pin_it_en(s_cf1_base, s_cf1_pin, HAL_DISABLE);

    /* SEL 电平：采电压 = sel_level，采电流 = 反相 */
    if (CF1_SAMPLE_VOLTAGE == type) {
        if (SOCK_METER_BL0937_SEL_LEVEL) { hal_gpio_pin_set(s_sel_base, s_sel_pin); }
        else                             { hal_gpio_pin_reset(s_sel_base, s_sel_pin); }
    } else {
        if (SOCK_METER_BL0937_SEL_LEVEL) { hal_gpio_pin_reset(s_sel_base, s_sel_pin); }
        else                             { hal_gpio_pin_set(s_sel_base, s_sel_pin); }
    }

    s_cf1_type = type;
    memset((void *)sd, 0, sizeof(pulse_sample_t));
    sd->convert_cnt = (uint8_t)keep_cnt;
    sd->desired_sample_us = (CF1_SAMPLE_VOLTAGE == type)
                            ? VOLTAGE_SAMPLE_US : CURRENT_SAMPLE_US_MAX;
    s_ovf_cf1 = 0u;

    hal_gpio_pin_clr_it_flag(s_cf1_base, s_cf1_pin);
    hal_gpio_pin_it_en(s_cf1_base, s_cf1_pin, HAL_ENABLE);
    NVIC_EnableIRQ(base);
}

/*===========================================================================*/
/* 1ms 定时器状态机                                                            */
/*===========================================================================*/
static uint32_t s_idle_wait_us = VOLTAGE_SAMPLE_DELAY_US;   /* IDLE 等待时长 */
static uint32_t s_idle_tick_cnt = 0u;                       /* IDLE 已等待时长 */

void METER_TIM_IRQHandler(void)
{
    if (!hal_tim_get_it_flag(METER_TIM_BASE, TIM_IT_FLAG_ACTIVE)) {
        return;
    }
    hal_tim_clr_it_flag(METER_TIM_BASE, TIM_IT_FLAG_ACTIVE);

    /* 时长累计 + 回绕计数(GPIO ISR 据此拼 µs 时基) */
    s_ovf_pow++;
    s_pow.actual_sample_us += METER_TIM_PERIOD_US;
    if (CF1_SAMPLE_VOLTAGE == s_cf1_type) {
        s_ovf_cf1++;
        s_volt.actual_sample_us += METER_TIM_PERIOD_US;
    } else if (CF1_SAMPLE_CURRENT == s_cf1_type) {
        s_ovf_cf1++;
        s_curr.actual_sample_us += METER_TIM_PERIOD_US;
    }

    if (s_is_cal) {
        /* 产测校准中：只累计时长，不切换不转换 */
        return;
    }

    /* ---- CF1 电压/电流分时切换 ---- */
    switch (s_cf1_type) {
        case CF1_SAMPLE_IDLE:
            s_idle_tick_cnt += METER_TIM_PERIOD_US;
            if (s_idle_tick_cnt >= s_idle_wait_us) {
                if (s_idle_wait_us == VOLTAGE_SAMPLE_DELAY_US) {
                    cf1_mode_sel(CF1_SAMPLE_VOLTAGE);
                } else {
                    cf1_mode_sel(CF1_SAMPLE_CURRENT);
                }
                s_cf1_type = (s_idle_wait_us == VOLTAGE_SAMPLE_DELAY_US)
                             ? CF1_SAMPLE_VOLTAGE : CF1_SAMPLE_CURRENT;
                s_idle_tick_cnt = 0u;
            }
            break;

        case CF1_SAMPLE_VOLTAGE:
            if (s_volt.actual_sample_us >= s_volt.desired_sample_us) {
                s_volt.convert_flag = 1u;
                cf1_mode_sel(CF1_SAMPLE_CURRENT);   /* 切到电流等待 */
                s_cf1_type = CF1_SAMPLE_IDLE;
                s_idle_wait_us  = CURRENT_SAMPLE_DELAY_US;
                s_idle_tick_cnt = 0u;
            }
            break;

        case CF1_SAMPLE_CURRENT:
            if (s_curr.actual_sample_us >= CURRENT_SAMPLE_US_DEF) {
                /* 小电流自动拉长窗口(边沿少于 50 = 电流很小) */
                s_curr.desired_sample_us =
                    (s_curr.edge_count < 50u) ? CURRENT_SAMPLE_US_MAX : CURRENT_SAMPLE_US_DEF;
            }
            if (s_curr.actual_sample_us >= s_curr.desired_sample_us) {
                s_curr.convert_flag = 1u;
                cf1_mode_sel(CF1_SAMPLE_VOLTAGE);   /* 切回电压等待 */
                s_cf1_type = CF1_SAMPLE_IDLE;
                s_idle_wait_us  = VOLTAGE_SAMPLE_DELAY_US;
                s_idle_tick_cnt = 0u;
            }
            break;

        default:
            break;
    }

    /* ---- 功率窗口 ---- */
    if (s_pow.actual_sample_us >= s_pow.desired_sample_us) {
        s_pow.convert_flag = 1u;
    }

    /* ---- 转换(在定时器 ISR 内，1ms 一次) ---- */
    if (s_volt.convert_flag) {
        s_volt.convert_flag = 0u;
        pulse_convert(&s_volt, s_std_v_x10, s_cal.v_period, &s_volt_x10);
    }
    if (s_curr.convert_flag) {
        s_curr.convert_flag = 0u;
        pulse_convert(&s_curr, s_std_i_ma, s_cal.i_period, &s_curr_ma);
    }
    if (s_pow.convert_flag) {
        s_pow.convert_flag = 0u;
        pulse_convert(&s_pow, s_std_p_x10, s_cal.p_period, &s_pow_x10);

        /* 电量累计(对照涂鸦 pf_number/pf_num)：带载时计 CF 脉冲，满 e_pnum 进位 1Wh。
         * 单窗口脉冲数超 ENERGY_SINGLE_MAX×e_pnum 视为高频毛刺，不计数。 */
        if ((s_pow_x10 > POWER_LOW_LIMIT_X10) &&
            (s_pow.edge_count < (uint32_t)(ENERGY_SINGLE_MAX * s_cal.e_pnum))) {
            s_pf_number += s_pow.edge_count - 1u;
            if (s_pf_number >= s_cal.e_pnum) {
                s_energy_wh += s_pf_number / s_cal.e_pnum;
                s_pf_number %= s_cal.e_pnum;
            }
        }

        /* 功率窗口滑动清零 */
        s_pow.edge_count = 1u;
        s_pow.actual_sample_us = 0u;
        s_pow.index = 0u;
        s_ovf_pow = 0u;
        memset((void *)&s_pow.period, 0, sizeof(s_pow.period));
    }
}

/*===========================================================================*/
/* 初始化 / 读取 / 校准                                                        */
/*===========================================================================*/
void hal_meter_init(void)
{
    gpio_init_t_def gpio_cfg;
    tim_init_t_def  tim_cfg;
    meter_cal_t     cal;

    /* 管脚换算 */
    if (!sock_io_lookup(SOCK_METER_BL0937_SEL_PIN, &s_sel_base, &s_sel_pin) ||
        !sock_io_lookup(SOCK_METER_BL0937_CF_PIN,  &s_cf_base,  &s_cf_pin)  ||
        !sock_io_lookup(SOCK_METER_BL0937_CF1_PIN, &s_cf1_base, &s_cf1_pin)) {
        LOG(LOG_LVL_ERROR, "[meter] bl0937 pin cfg invalid (sel/cf/cf1)\r\n");
        return;
    }

    /* SEL：输出，默认选电压 */
    gpio_cfg.pin = s_sel_pin;  gpio_cfg.pull = GPIO_PULL_NONE;
    gpio_cfg.speed = GPIO_HIGH_SPEED;  gpio_cfg.mode = GPIO_MODE_DIGITAL;
    gpio_cfg.dir = GPIO_OUTPUT;
    hal_gpio_init(s_sel_base, &gpio_cfg);

    /* CF/CF1：中断配置(在前) + 输入 gpio_init(在后) —— 顺序严格对照涂鸦
     * tdd_energy_monitor_hardware_init：tkl_gpio_irq_init/enable → tkl_gpio_init。
     * 上下拉由 SOCK_METER_BL0937_INPUT_PULLUP 选，下降沿中断。 */
    hal_gpio_pin_it_cfg(s_cf_base,  s_cf_pin,  GPIO_INT_FALLING);
    hal_gpio_pin_it_cfg(s_cf1_base, s_cf1_pin, GPIO_INT_FALLING);
    hal_gpio_pin_it_en(s_cf_base,  s_cf_pin,  HAL_ENABLE);
    hal_gpio_pin_it_en(s_cf1_base, s_cf1_pin, HAL_ENABLE);
    NVIC_EnableIRQ((s_cf_base  == GPIOA_BASE) ? GPIOA_IRQn : GPIOB_IRQn);
    NVIC_EnableIRQ((s_cf1_base == GPIOA_BASE) ? GPIOA_IRQn : GPIOB_IRQn);

    gpio_cfg.pull = SOCK_METER_BL0937_INPUT_PULLUP ? GPIO_PULL_UP : GPIO_PULL_DOWN;
    gpio_cfg.dir  = GPIO_INPUT;
    hal_gpio_init(s_cf_base,  &gpio_cfg);
    hal_gpio_init(s_cf1_base, &gpio_cfg);

    /* 加载校准系数(KV 优先，未命中用出厂参考) */
    if ((param_get_blob(STORE_KEY_METERCAL, &cal, sizeof(cal)) == (int)sizeof(cal)) &&
        (cal.magic == METER_CAL_MAGIC) &&
        (cal.v_period > 0u) && (cal.i_period > 0u) &&
        (cal.p_period > 0u) && (cal.e_pnum > 0u)) {
        s_cal = cal;
        LOG(LOG_LVL_INFO, "[meter] bl0937 cal from kv: v=%u i=%u p=%u e=%u\r\n",
            (unsigned)s_cal.v_period, (unsigned)s_cal.i_period,
            (unsigned)s_cal.p_period, (unsigned)s_cal.e_pnum);
    } else {
        LOG(LOG_LVL_INFO, "[meter] bl0937 cal default(ref): v=%u i=%u p=%u e=%u\r\n",
            (unsigned)s_cal.v_period, (unsigned)s_cal.i_period,
            (unsigned)s_cal.p_period, (unsigned)s_cal.e_pnum);
    }

    /* 1ms 硬件定时器：1µs/tick，TIM_USER_DEF_CNT_MODE 自动重载 */
    memset(&s_volt, 0, sizeof(s_volt));
    memset(&s_curr, 0, sizeof(s_curr));
    memset(&s_pow,  0, sizeof(s_pow));
    s_pow.desired_sample_us = POWER_SAMPLE_US;
    s_cf1_type = CF1_SAMPLE_IDLE;
    s_idle_wait_us = VOLTAGE_SAMPLE_DELAY_US;
    s_idle_tick_cnt = 0u;

    memset(&tim_cfg, 0, sizeof(tim_cfg));   /* tim_load2_value 等字段必须清零，否则断言 */
    tim_cfg.tim_mode = TIM_USER_DEF_CNT_MODE;
    tim_cfg.tim_load_value = METER_TIM_PERIOD_US;
    tim_cfg.tim_div = (hal_clock_get_apb0_clk() / 1000000u) - 1u;   /* 1µs */
    hal_tim_init(METER_TIM_BASE, &tim_cfg);
    hal_tim_en(METER_TIM_BASE, HAL_ENABLE);
    hal_tim_it_cfg(METER_TIM_BASE, TIM_IT_FLAG_ACTIVE, HAL_ENABLE);
    NVIC_EnableIRQ(METER_TIM_IRQn);

    LOG(LOG_LVL_INFO, "[meter] bl0937 init ok (tim=%u sel=%u cf=%u cf1=%u)\r\n",
        (unsigned)SOCK_METER_BL0937_TIMER_ID,
        (unsigned)SOCK_METER_BL0937_SEL_PIN,
        (unsigned)SOCK_METER_BL0937_CF_PIN,
        (unsigned)SOCK_METER_BL0937_CF1_PIN);
}

void hal_meter_read(float *voltage, float *current, float *power)
{
    uint32_t v = s_volt_x10;
    uint32_t i = s_curr_ma;
    uint32_t p = s_pow_x10;

    /* 空载(<3W)：电流/功率清零，避免无负载时的零漂误报 */
    if (p < POWER_LOW_LIMIT_X10) {
        i = 0u;
        p = 0u;
    }

    if (voltage) { *voltage = (float)v / 10.0f; }
    if (current) { *current = (float)i / 1000.0f; }
    if (power)   { *power   = (float)p / 10.0f; }

    /* 诊断快照(~2s 一条)：
     *   cf:/cf1: 后的 ~ 表示两次快照间电平翻转(芯片有输出)；= 恒定(无信号/接线)
     *   pow.t(actual_sample_us) 增长 → 1ms 定时器 ISR 存活
     *   e(edge_count) 增长 → GPIO 下降沿中断存活
     *   e 增长但 v/i/p 恒 0 → 周期换算问题；e 恒 0 但电平翻转 → 中断配置问题 */
    {
        static uint32_t s_dbg_last_ms = 0;
        static uint8_t  s_dbg_last_cf_lvl = 0xFFu;
        static uint8_t  s_dbg_last_cf1_lvl = 0xFFu;
        uint32_t now_ms = (uint32_t)OS_GetTicks() * (uint32_t)portTICK_PERIOD_MS;

        if ((now_ms - s_dbg_last_ms) >= 2000u) {
            uint8_t cf_lvl  = hal_gpio_pin_read(s_cf_base,  s_cf_pin);
            uint8_t cf1_lvl = hal_gpio_pin_read(s_cf1_base, s_cf1_pin);
            uint8_t sel_lvl = hal_gpio_pin_read(s_sel_base, s_sel_pin);
            s_dbg_last_ms = now_ms;
            LOG(LOG_LVL_INFO,
                "[meter] dbg: v=%u i=%u p=%u | cf:%u%s cf1:%u%s sel:%u type=%u | "
                "pow(e=%u t=%uk) volt(e=%u t=%uk) curr(e=%u t=%uk)\r\n",
                (unsigned)v, (unsigned)i, (unsigned)p,
                (unsigned)cf_lvl,  (cf_lvl  == s_dbg_last_cf_lvl)  ? "=" : "~",
                (unsigned)cf1_lvl, (cf1_lvl == s_dbg_last_cf1_lvl) ? "=" : "~",
                (unsigned)sel_lvl,
                (unsigned)s_cf1_type,
                (unsigned)s_pow.edge_count,  (unsigned)(s_pow.actual_sample_us / 1000u),
                (unsigned)s_volt.edge_count, (unsigned)(s_volt.actual_sample_us / 1000u),
                (unsigned)s_curr.edge_count, (unsigned)(s_curr.actual_sample_us / 1000u));
            s_dbg_last_cf_lvl  = cf_lvl;
            s_dbg_last_cf1_lvl = cf1_lvl;

            /* 全管脚电平快照：chg 为两次快照间翻转的脚(bit i = PAi/PBi)。
             * 持续翻转(每条都有) = 该脚上有脉冲信号 → 即 CF/CF1 实际走线。
             * 预期会翻转的自身输出：SEL=PB6、网络灯=PA6(闪)、继电器=PB3(动作时)、
             * 日志串口=PB8/PB9(打印本身)；其余翻转脚 = 芯片信号。悬空脚偶发翻转，
             * 以"连续多条都翻转"为准。 */
            {
                static uint32_t s_io_last_a = 0u, s_io_last_b = 0u;
                static bool s_io_first = true;
                uint32_t la = 0u, lb = 0u, i;

                for (i = 0u; i < 16u; i++) {
                    la |= (uint32_t)(hal_gpio_pin_read(GPIOA_BASE, (gpio_pin_t)(1u << i)) ? 1u : 0u) << i;
                    lb |= (uint32_t)(hal_gpio_pin_read(GPIOB_BASE, (gpio_pin_t)(1u << i)) ? 1u : 0u) << i;
                }
                if (!s_io_first) {
                    LOG(LOG_LVL_INFO, "[meter] io: PA=%04x PB=%04x | chg PA=%04x PB=%04x\r\n",
                        (unsigned)la, (unsigned)lb,
                        (unsigned)(la ^ s_io_last_a), (unsigned)(lb ^ s_io_last_b));
                }
                s_io_last_a = la;
                s_io_last_b = lb;
                s_io_first  = false;
            }
        }
    }
}

uint32_t hal_meter_energy_wh(void)
{
    return s_energy_wh;
}

/**
 * 产测校准(阻塞 ~8s，线程上下文调用)：
 *   1. 切电压采样 → 等稳定 700ms + 采样 1s → 取电压周期
 *   2. 切电流采样 → 等稳定 1s + 采样 0.1Wh 对应时长(86.4W≈4.2s) → 取电流/功率周期
 *   3. 三路周期写入 KV(STORE_KEY_METERCAL)，恢复运行
 */
int hal_meter_calibrate(uint32_t v_x10, uint32_t i_ma, uint32_t p_x10)
{
    uint32_t power_sample_ms;
    pulse_sample_t v_snap, c_snap, p_snap;
    meter_cal_t cal;

    if ((v_x10 == 0u) || (i_ma == 0u) || (p_x10 == 0u)) {
        return -1;
    }
    s_std_v_x10 = v_x10;
    s_std_i_ma  = i_ma;
    s_std_p_x10 = p_x10;

    /* 0.1Wh 对应的采样时长(ms)：3600000/P(W)/10 */
    power_sample_ms = 1000u * 3600u / p_x10;

    s_is_cal = 1u;

    /* ---- 电压 ---- */
    cf1_mode_sel(CF1_SAMPLE_VOLTAGE);
    s_cf1_type = CF1_SAMPLE_VOLTAGE;
    s_is_cal = 1u;   /* cf1_mode_sel 不动 is_cal，确保状态机停切换 */
    OS_MsDelay((VOLTAGE_SAMPLE_DELAY_US + VOLTAGE_SAMPLE_US) / 1000u + 50u);
    v_snap = s_volt;

    /* ---- 电流 + 功率 ---- */
    cf1_mode_sel(CF1_SAMPLE_CURRENT);
    s_cf1_type = CF1_SAMPLE_CURRENT;
    OS_MsDelay((CURRENT_SAMPLE_DELAY_US / 1000u) + power_sample_ms + 100u);
    c_snap = s_curr;
    p_snap = s_pow;

    s_is_cal = 0u;

    /* ---- 提取周期(同涂鸦：优先最近单周期，否则窗口平均) ---- */
    cal.magic = METER_CAL_MAGIC;
    if (v_snap.period[(v_snap.index > 0u) ? (v_snap.index - 1u) : (SAMPLE_CACHE_NUMBER - 1u)]
        > SINGLE_PERIOD_TRUST_US) {
        cal.v_period = v_snap.period[(v_snap.index > 0u) ? (v_snap.index - 1u) : (SAMPLE_CACHE_NUMBER - 1u)];
    } else if (v_snap.edge_count > 1u) {
        cal.v_period = v_snap.actual_sample_us / v_snap.edge_count;
    } else {
        goto __FAIL;
    }

    if (c_snap.period[(c_snap.index > 0u) ? (c_snap.index - 1u) : (SAMPLE_CACHE_NUMBER - 1u)]
        > SINGLE_PERIOD_TRUST_US) {
        cal.i_period = c_snap.period[(c_snap.index > 0u) ? (c_snap.index - 1u) : (SAMPLE_CACHE_NUMBER - 1u)];
    } else if (c_snap.edge_count > 1u) {
        cal.i_period = c_snap.actual_sample_us / c_snap.edge_count;
    } else {
        goto __FAIL;
    }

    if (p_snap.period[(p_snap.index > 0u) ? (p_snap.index - 1u) : (SAMPLE_CACHE_NUMBER - 1u)]
        > SINGLE_PERIOD_TRUST_US) {
        cal.p_period = p_snap.period[(p_snap.index > 0u) ? (p_snap.index - 1u) : (SAMPLE_CACHE_NUMBER - 1u)];
    } else if (p_snap.edge_count > 1u) {
        cal.p_period = p_snap.actual_sample_us / p_snap.edge_count;
    } else {
        goto __FAIL;
    }

    /* 电量系数随功率周期一并重算：e_pnum = 36e9 / (P_std[0.1W] × T_cf[µs])。 */
    cal.e_pnum = (uint32_t)(36000000000ull / ((uint64_t)p_x10 * cal.p_period));
    if (cal.e_pnum == 0u) {
        goto __FAIL;
    }

    if (param_set_blob(STORE_KEY_METERCAL, &cal, sizeof(cal)) != 0) {
        LOG(LOG_LVL_ERROR, "[meter] cal kv write fail\r\n");
        goto __FAIL;
    }
    s_cal = cal;
    LOG(LOG_LVL_INFO, "[meter] cal ok: v=%u i=%u p=%u e=%u (std %u/%u/%u)\r\n",
        (unsigned)cal.v_period, (unsigned)cal.i_period, (unsigned)cal.p_period,
        (unsigned)cal.e_pnum,
        (unsigned)v_x10, (unsigned)i_ma, (unsigned)p_x10);

    /* 恢复正常运行 */
    s_cf1_type = CF1_SAMPLE_IDLE;
    s_idle_wait_us = VOLTAGE_SAMPLE_DELAY_US;
    s_idle_tick_cnt = 0u;
    memset((void *)&s_volt, 0, sizeof(s_volt));
    memset((void *)&s_curr, 0, sizeof(s_curr));
    memset((void *)&s_pow,  0, sizeof(s_pow));
    s_pow.desired_sample_us = POWER_SAMPLE_US;
    return 0;

__FAIL:
    LOG(LOG_LVL_ERROR, "[meter] cal fail: no pulse (v=%u,%u c=%u,%u p=%u,%u)\r\n",
        (unsigned)v_snap.actual_sample_us, (unsigned)v_snap.edge_count,
        (unsigned)c_snap.actual_sample_us, (unsigned)c_snap.edge_count,
        (unsigned)p_snap.actual_sample_us, (unsigned)p_snap.edge_count);
    /* 恢复运行(保留原系数) */
    s_cf1_type = CF1_SAMPLE_IDLE;
    s_idle_wait_us = VOLTAGE_SAMPLE_DELAY_US;
    s_idle_tick_cnt = 0u;
    memset((void *)&s_volt, 0, sizeof(s_volt));
    memset((void *)&s_curr, 0, sizeof(s_curr));
    memset((void *)&s_pow,  0, sizeof(s_pow));
    s_pow.desired_sample_us = POWER_SAMPLE_US;
    return -1;
}

#endif /* SOCK_METER_CHIP_BL0937 */

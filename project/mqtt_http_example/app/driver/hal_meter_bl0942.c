/**
 * @file hal_meter_bl0942.c
 * @brief 计量驱动 —— BL0942(UART 4800bps)，移植自涂鸦 tdd_energy_monitor_bl0942.c，
 *        UART 收发改用工程 serial 框架(SOCK_METER_UART_ID 对应串口)。
 *
 * 选中条件：SOCK_METER_CHIP == SOCK_METER_CHIP_BL0942。
 *
 * 帧格式(21B 全帧)：
 *   发 [0x58|addr][0xAA] → 收 [HEAD][I_RMS3][V_RMS3][I_FAST3][WATT3][CF_CNT3][FREQ3][STATUS1][CHK1]
 *   校验 = ~(cmd + 帧头起至 CHK 前所有字节之和) 的低 8 位。
 *
 * 换算(手册系数，V_ref=1.218V/R1=510Ω/R2=390kΩ*5/RL=1mΩ)：
 *   电压 0.1V = V_RMS × 10 / v_coe ；电流 mA = I_RMS × 100 / i_coe ；功率 0.1W = |WATT| × 100 / p_coe
 *   WATT bit23 为符号位(负功=发电)。
 *
 * 采样节奏：后台线程 900ms 一帧(首帧延迟 1s 保证芯片上电稳定)。
 *
 * 产测校准(hal_meter_calibrate)：标准负载下等 0.1Wh 对应时长后采一帧，
 * 用实测寄存器原始值反推三路系数(比涂鸦"仅校准电量脉冲"更直接)，持久化到
 * KV(STORE_KEY_METERCAL)；上电加载，未命中用手册默认系数。
 *
 * 电量(PowerConsumption)由上层 socket_energy 按 P 积分，本驱动不做电量。
 */

#include "socket_app_config.h"

#if (SOCK_METER_ENABLE) && (SOCK_METER_CHIP == SOCK_METER_CHIP_BL0942)

#include "socket_hal.h"
#include "socket_param.h"       /* STORE_KEY_METERCAL 持久化 */
#include "serial.h"             /* UART 收发(带环形缓冲/中断) */

#include "osal/osal.h"
#include "utils/debug/log.h"

#include <string.h>

/*===========================================================================*/
/* BL0942 参数(对照涂鸦 tdd_energy_monitor_bl0942.c)                            */
/*===========================================================================*/
#define BL0942_UART_BAUD        4800u
#define BL0942_SAMPLE_PERIOD_MS 900u    /* 采样周期 */
#define BL0942_FIRST_DELAY_MS   1000u   /* 首帧延迟(芯片上电稳定) */
#define BL0942_RX_TIMEOUT_MS    200u    /* 单帧接收超时 */
#define BL0942_FRAME_LEN        21u     /* 全帧长度 */
#define BL0942_READ_FLAG        0x50u   /* 读命令基址(OR 上 0x08|addr) */

/* 手册默认系数(标准外围：V_ref 1.218V / R1 510Ω / R2 390kΩ*5 / RL 1mΩ)。 */
#define BL0942_V_COE_DEFAULT    15883u
#define BL0942_I_COE_DEFAULT    25121u  /* 已 /10，见涂鸦注释(避免 ×100 溢出) */
#define BL0942_P_COE_DEFAULT    6230u   /* 已 ×10，见涂鸦注释 */

/* 帧内偏移 */
#define BL0942_OFF_HEAD         0u
#define BL0942_OFF_I_RMS        1u
#define BL0942_OFF_V_RMS        4u
#define BL0942_OFF_WATT         10u
#define BL0942_OFF_CHK          (BL0942_FRAME_LEN - 1u)

/* 空载阈值：功率低于 2.0W 时电流/功率清零(0.1W 单位，对照涂鸦 power<20)。 */
#define BL0942_POWER_LOW_X10    20u

/* 校准系数(持久化结构，magic 防误读) */
typedef struct {
    uint32_t magic;
    uint32_t v_coe;
    uint32_t i_coe;
    uint32_t p_coe;
} meter_cal_t;

#define METER_CAL_MAGIC   0x4D434C32u   /* "MCL2" */

/*===========================================================================*/
/* 运行状态                                                                   */
/*===========================================================================*/
static Serial_t       s_ser;
static OS_Thread_t    s_task;
static OS_Mutex_t     s_lock;
static volatile bool  s_task_run = false;

static uint8_t  s_drv_addr;              /* 0x08 | strap addr */
static meter_cal_t s_cal = {
    .magic = METER_CAL_MAGIC,
    .v_coe = BL0942_V_COE_DEFAULT,
    .i_coe = BL0942_I_COE_DEFAULT,
    .p_coe = BL0942_P_COE_DEFAULT,
};

static volatile uint32_t s_volt_x10 = 0; /* 转换结果：0.1V */
static volatile uint32_t s_curr_ma = 0;  /* mA */
static volatile uint32_t s_pow_x10  = 0; /* 0.1W */

#define METER_TASK_STACK   (2u * 1024u)

/*===========================================================================*/
/* UART 帧事务                                                                */
/*===========================================================================*/
static uint8_t bl0942_checksum(uint8_t cmd, const uint8_t *data, uint32_t len)
{
    uint8_t sum = cmd;
    uint32_t i;

    for (i = 0; i < len; i++) {
        sum = (uint8_t)(sum + data[i]);
    }
    return (uint8_t)(~sum);
}

/** 读 21B 全帧(阻塞，带超时)。0=成功。 */
static int bl0942_read_frame(uint8_t *frame)
{
    uint8_t cmd[2];
    uint32_t got = 0u;
    uint32_t waited = 0u;

    serial_purge_rx(&s_ser);

    cmd[0] = (uint8_t)(BL0942_READ_FLAG | (s_drv_addr & 0x0Fu));
    cmd[1] = 0xAAu;
    serial_write(&s_ser, cmd, sizeof(cmd));

    while ((got < BL0942_FRAME_LEN) && (waited < BL0942_RX_TIMEOUT_MS)) {
        got += serial_read(&s_ser, &frame[got], BL0942_FRAME_LEN - got);
        if (got < BL0942_FRAME_LEN) {
            OS_MsDelay(10u);
            waited += 10u;
        }
    }
    if (got < BL0942_FRAME_LEN) {
        return -1;   /* 超时 */
    }
    if (bl0942_checksum(cmd[0], frame, BL0942_FRAME_LEN - 1u) != frame[BL0942_OFF_CHK]) {
        return -2;   /* 校验错 */
    }
    return 0;
}

/** 帧 24bit 字段(小端三字节) */
static uint32_t bl0942_field24(const uint8_t *frame, uint32_t off)
{
    return ((uint32_t)frame[off] << 0) | ((uint32_t)frame[off + 1u] << 8) |
           ((uint32_t)frame[off + 2u] << 16);
}

/** 一帧 → 有效值缓存(0.1V / mA / 0.1W)。 */
static void bl0942_convert(const uint8_t *frame)
{
    uint32_t v_raw = bl0942_field24(frame, BL0942_OFF_V_RMS);
    uint32_t i_raw = bl0942_field24(frame, BL0942_OFF_I_RMS);
    uint32_t p_raw = bl0942_field24(frame, BL0942_OFF_WATT);

    /* WATT bit23 符号位：负功取补码(本实现仅取幅值，负功率按 0 处理) */
    if (p_raw & 0x800000u) {
        p_raw = 0u;
    }

    s_volt_x10 = (uint32_t)(((uint64_t)v_raw * 10u) / s_cal.v_coe);
    s_curr_ma  = (uint32_t)(((uint64_t)i_raw * 100u) / s_cal.i_coe);
    s_pow_x10  = (uint32_t)(((uint64_t)p_raw * 100u) / s_cal.p_coe);
}

/*===========================================================================*/
/* 后台采样线程                                                               */
/*===========================================================================*/
static void bl0942_task_entry(void *arg)
{
    uint8_t frame[BL0942_FRAME_LEN];
    uint32_t fail_cnt = 0u;

    (void)arg;

    OS_MsDelay(BL0942_FIRST_DELAY_MS);

    while (s_task_run) {
        OS_MutexLock(&s_lock, OS_WAIT_FOREVER);
        int ret = bl0942_read_frame(frame);
        if (ret == 0) {
            bl0942_convert(frame);
            fail_cnt = 0u;
        } else {
            /* 连续失败只打一条日志，避免刷屏 */
            if ((fail_cnt == 0u) || (fail_cnt == 100u)) {
                LOG(LOG_LVL_WARN, "[meter] bl0942 frame %s (cnt=%u)\r\n",
                    (ret == -1) ? "timeout" : "checksum err", (unsigned)fail_cnt);
            }
            fail_cnt++;
        }
        OS_MutexUnlock(&s_lock);
        OS_MsDelay(BL0942_SAMPLE_PERIOD_MS);
    }
}

/*===========================================================================*/
/* 初始化 / 读取 / 校准                                                        */
/*===========================================================================*/
static void bl0942_rx_cb(void)
{
    /* serial 框架 rx 回调(中断上下文)，数据已在 fifo，无需处理 */
}

void hal_meter_init(void)
{
    meter_cal_t cal;

    /* UART 初始化(SOCK_METER_UART_ID，默认 UART1=PA2/PA3；UART0 是日志口勿用) */
    serial_init(&s_ser, (serial_port_id_t)SOCK_METER_UART_ID, BL0942_UART_BAUD, bl0942_rx_cb);
    s_drv_addr = (uint8_t)(0x08u | (SOCK_METER_BL0942_ADDR & 0x03u));

    /* 加载校准系数(KV 优先，未命中用手册默认) */
    if ((param_get_blob(STORE_KEY_METERCAL, &cal, sizeof(cal)) == (int)sizeof(cal)) &&
        (cal.magic == METER_CAL_MAGIC) &&
        (cal.v_coe > 0u) && (cal.i_coe > 0u) && (cal.p_coe > 0u)) {
        s_cal = cal;
        LOG(LOG_LVL_INFO, "[meter] bl0942 cal from kv: v=%u i=%u p=%u\r\n",
            (unsigned)s_cal.v_coe, (unsigned)s_cal.i_coe, (unsigned)s_cal.p_coe);
    } else {
        LOG(LOG_LVL_INFO, "[meter] bl0942 coe default: v=%u i=%u p=%u\r\n",
            (unsigned)s_cal.v_coe, (unsigned)s_cal.i_coe, (unsigned)s_cal.p_coe);
    }

    OS_MutexCreate(&s_lock);
    s_task_run = true;
    if (OS_OK != OS_ThreadCreate(&s_task, "Meter0942", bl0942_task_entry, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, METER_TASK_STACK)) {
        s_task_run = false;
        LOG(LOG_LVL_ERROR, "[meter] bl0942 task create fail\r\n");
        return;
    }
    LOG(LOG_LVL_INFO, "[meter] bl0942 init ok (uart=%u addr=0x%02X)\r\n",
        (unsigned)SOCK_METER_UART_ID, s_drv_addr);
}

void hal_meter_read(float *voltage, float *current, float *power)
{
    uint32_t v = s_volt_x10;
    uint32_t i = s_curr_ma;
    uint32_t p = s_pow_x10;

    /* 空载(<2W)：电流/功率清零(串口数字芯片的零漂) */
    if (p < BL0942_POWER_LOW_X10) {
        i = 0u;
        p = 0u;
    }

    if (voltage) { *voltage = (float)v / 10.0f; }
    if (current) { *current = (float)i / 1000.0f; }
    if (power)   { *power   = (float)p / 10.0f; }
}

/**
 * 产测校准(阻塞 ~0.1Wh 时长 + 采样，线程上下文调用)：
 *   标准负载下等待 0.1Wh(86.4W≈4.2s)让芯片 RMS 稳定 → 读一帧 →
 *   用实测原始值反推系数(coe = raw×倍率/标准值) → 写 KV。
 */
int hal_meter_calibrate(uint32_t v_x10, uint32_t i_ma, uint32_t p_x10)
{
    uint8_t  frame[BL0942_FRAME_LEN];
    uint32_t wait_ms;
    uint32_t v_raw, i_raw, p_raw;
    meter_cal_t cal;

    if ((v_x10 == 0u) || (i_ma == 0u) || (p_x10 == 0u)) {
        return -1;
    }

    OS_MutexLock(&s_lock, OS_WAIT_FOREVER);

    /* 0.1Wh 对应的稳定等待时长(ms)：3600000/P(W)/10 */
    wait_ms = 1000u * 3600u / p_x10;
    OS_MsDelay(wait_ms);

    if (bl0942_read_frame(frame) != 0) {
        OS_MutexUnlock(&s_lock);
        LOG(LOG_LVL_ERROR, "[meter] bl0942 cal: frame read fail\r\n");
        return -1;
    }

    v_raw = bl0942_field24(frame, BL0942_OFF_V_RMS);
    i_raw = bl0942_field24(frame, BL0942_OFF_I_RMS);
    p_raw = bl0942_field24(frame, BL0942_OFF_WATT);
    if (p_raw & 0x800000u) {
        p_raw = 0u;   /* 负功无法校准 */
    }
    if ((v_raw == 0u) || (i_raw == 0u) || (p_raw == 0u)) {
        OS_MutexUnlock(&s_lock);
        LOG(LOG_LVL_ERROR, "[meter] bl0942 cal: raw zero (v=%u i=%u p=%u)\r\n",
            (unsigned)v_raw, (unsigned)i_raw, (unsigned)p_raw);
        return -1;
    }

    /* 系数 = raw × 倍率 / 标准值(与换算公式互逆) */
    cal.magic = METER_CAL_MAGIC;
    cal.v_coe = (uint32_t)(((uint64_t)v_raw * 10u) / v_x10);
    cal.i_coe = (uint32_t)(((uint64_t)i_raw * 100u) / i_ma);
    cal.p_coe = (uint32_t)(((uint64_t)p_raw * 100u) / p_x10);

    if (param_set_blob(STORE_KEY_METERCAL, &cal, sizeof(cal)) != 0) {
        OS_MutexUnlock(&s_lock);
        LOG(LOG_LVL_ERROR, "[meter] bl0942 cal kv write fail\r\n");
        return -1;
    }
    s_cal = cal;

    /* 立即用新系数刷新缓存 */
    bl0942_convert(frame);
    OS_MutexUnlock(&s_lock);

    LOG(LOG_LVL_INFO, "[meter] bl0942 cal ok: v=%u i=%u p=%u (raw %u/%u/%u)\r\n",
        (unsigned)cal.v_coe, (unsigned)cal.i_coe, (unsigned)cal.p_coe,
        (unsigned)v_raw, (unsigned)i_raw, (unsigned)p_raw);
    return 0;
}

#endif /* SOCK_METER_CHIP_BL0942 */

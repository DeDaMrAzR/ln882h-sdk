/**
 * @file hal_meter_bl0942.c
 * @brief 计量驱动 —— BL0942(UART 4800,寄存器映射移植自涂鸦 tdd_energy_monitor_bl0942)。
 *
 * 选中条件：SOCK_METER_CHIP == SOCK_METER_CHIP_BL0942。
 *
 * 状态：框架/骨架。寄存器映射、帧格式、校准换算公式已就位；UART 收发事务待按
 *       LN882H UART HAL 实现(见 hal_meter_read 内 TODO)。切换本芯片后首次采样会打印告警。
 * 校准：产测写入 KV 的系数优先，否则用 SOCK_METER_CAL_* 编译默认值。
 *
 * BL0942 要点：
 *   - UART 4800bps，片选地址 addr 0~3(由 [A1,A2_NCS] 管脚决定，默认下拉=0)。
 *   - 读帧：[cmd=0x58|addr][reg][checksum]；返回 [reg][d3][d2][d1][checksum]。
 *   - 软复位：写 0x5A5A5A 到 REG_SOFT_RESET；写寄存器前需 REG_USR_WRPROT 写 0x55 解锁。
 */
#include "socket_app_config.h"

#if (SOCK_METER_ENABLE) && (SOCK_METER_CHIP == SOCK_METER_CHIP_BL0942)

#include "socket_hal.h"
#include "osal/osal.h"
#include "utils/debug/log.h"

/* ---- 寄存器映射 ---- */
#define BL0942_REG_I_RMS       0x03u   /* 电流有效值(无符号) */
#define BL0942_REG_V_RMS       0x04u   /* 电压有效值(无符号) */
#define BL0942_REG_WATT        0x06u   /* 有功功率(有符号) */
#define BL0942_REG_CF_CNT      0x07u   /* 有功电能脉冲计数(无符号) */
#define BL0942_REG_FREQ        0x08u   /* 线电压频率 */
#define BL0942_REG_SOFT_RESET  0x1Cu   /* 写 0x5A5A5A 复位用户区 */
#define BL0942_REG_USR_WRPROT  0x1Du   /* 写 0x55 解锁用户寄存器写 */

#define BL0942_UART_BAUD       4800u
#define BL0942_UART_READ_FLAG  0x58u   /* 读命令基址，OR 上 addr(0~3) */
#define BL0942_DEFAULT_ADDR    SOCK_METER_UART_ID  /* 复用 UART ID 占位；真实 addr 由片选管脚定 */

static bool s_warned = false;

/* TODO: 按 LN882H UART HAL 实现寄存器读事务：
 *   发 [0x58|addr][reg][checksum]，收 [reg][d3][d2][d1][checksum]，组 24bit 原值。
 *   返回 0=成功。 */
static int bl0942_read_reg(uint8_t reg, uint32_t *raw)
{
    (void)reg;
    if (raw) { *raw = 0; }
    return -1;   /* 未实现 */
}

void hal_meter_read(float *voltage, float *current, float *power)
{
    uint32_t raw_v = 0, raw_i = 0, raw_p = 0;

    if (!s_warned) {
        LOG(LOG_LVL_WARN, "[meter] BL0942 skeleton: UART register read TODO\r\n");
        s_warned = true;
    }

    bl0942_read_reg(BL0942_REG_V_RMS, &raw_v);
    bl0942_read_reg(BL0942_REG_I_RMS, &raw_i);
    bl0942_read_reg(BL0942_REG_WATT,  &raw_p);

    /* 校准换算(产测系数优先于编译默认值)：
     *   V = raw_v / v_coef ; I = raw_i / i_coef ; P = raw_p / p_coef
     *   系数 = 产测时 raw 读数 / 标准量(SOCK_METER_CAL_*，×10 定点)。 */
    /* TODO: 从 KV 读取系数，未命中则用 SOCK_METER_CAL_VOLTAGE/CURRENT/POWER。 */
    if (voltage) { *voltage = (float)raw_v; }   /* TODO: ÷ v_coef */
    if (current) { *current = (float)raw_i; }   /* TODO: ÷ i_coef */
    if (power)   { *power   = (float)raw_p; }   /* TODO: ÷ p_coef */
}

#endif /* SOCK_METER_CHIP_BL0942 */

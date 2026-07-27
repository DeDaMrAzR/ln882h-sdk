/**
 * @file hal_meter_bl0937.c
 * @brief 计量驱动 —— BL0937/HLW8012(CF/CF1 脉冲频率计量)。
 *
 * 选中条件：SOCK_METER_CHIP == SOCK_METER_CHIP_BL0937。
 *
 * 状态：骨架。BL0937 通过 CF(有功功率)/CF1(电压或电流，由 SEL 选择) 脉冲频率计量，
 *       需 GPIO + 定时器输入捕获测频；事务待按 LN882H 定时器/GPIO HAL 实现。
 *       切换本芯片后首次采样会打印告警。
 * 校准：同 BL0942，产测系数优先于 SOCK_METER_CAL_*。
 */
#include "socket_app_config.h"

#if (SOCK_METER_ENABLE) && (SOCK_METER_CHIP == SOCK_METER_CHIP_BL0937)

#include "socket_hal.h"
#include "osal/osal.h"
#include "utils/debug/log.h"

/* TODO: 按板子配置 CF/CF1/SEL 管脚，并用定时器输入捕获测脉冲频率。
 *   P = freq_cf / p_coef ; V = freq_cf1(SEL=V) / v_coef ; I = freq_cf1(SEL=I) / i_coef */
static bool s_warned = false;

void hal_meter_read(float *voltage, float *current, float *power)
{
    if (!s_warned) {
        LOG(LOG_LVL_WARN, "[meter] BL0937 skeleton: CF/CF1 pulse capture TODO\r\n");
        s_warned = true;
    }
    /* TODO: 测 CF/CF1 频率，按校准系数(SOCK_METER_CAL_*)换算。 */
    if (voltage) { *voltage = 0.0f; }
    if (current) { *current = 0.0f; }
    if (power)   { *power   = 0.0f; }
}

#endif /* SOCK_METER_CHIP_BL0937 */

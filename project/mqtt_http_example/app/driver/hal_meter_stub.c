/**
 * @file hal_meter_stub.c
 * @brief 计量驱动 —— 桩(模拟值)。
 *
 * 选中条件：SOCK_METER_CHIP == SOCK_METER_CHIP_STUB(默认)。
 * 无计量 IC 时使用：任意通道导通即视为带载，电压≈220V，电流/功率随时间小幅波动。
 * 真实硬件接入后切换 SOCK_METER_CHIP 为 BL0942/BL0937 并实现对应驱动即可。
 */
#include "socket_app_config.h"

#if (SOCK_METER_ENABLE) && (SOCK_METER_CHIP == SOCK_METER_CHIP_STUB)

#include "socket_hal.h"
#include "osal/osal.h"

#include <math.h>

void hal_meter_init(void)
{
    /* 模拟芯片无需硬件初始化 */
}

void hal_meter_read(float *voltage, float *current, float *power)
{
    /* 任意通道导通即视为带载(通道数由配置决定)。 */
    bool loaded = false;
    for (uint8_t i = 0; i < HAL_RELAY_CH_MAX; i++) {
        if (hal_relay_get(i)) {
            loaded = true;
            break;
        }
    }

    float v = 220.0f;
    uint32_t t = OS_GetTicks();
    /* 系统 tick 产生缓慢变化，模拟负载波动。 */
    float ripple = (loaded ? (0.45f + 0.10f * sinf((float)t / 3000.0f)) : 0.0f);

    if (voltage) { *voltage = v; }
    if (current) { *current = ripple; }
    if (power)   { *power   = v * ripple; }
}

int hal_meter_calibrate(uint32_t v_x10, uint32_t i_ma, uint32_t p_x10)
{
    (void)v_x10; (void)i_ma; (void)p_x10;
    return -1;   /* 模拟芯片无校准 */
}

#endif /* SOCK_METER_CHIP_STUB */

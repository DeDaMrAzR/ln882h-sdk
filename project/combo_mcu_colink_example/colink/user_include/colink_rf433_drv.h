/**
 * @file colink_rf433_drv.h
 * @brief 433 遥控组件 - 驱动层（定时查询方式），LN882H/colink 适配版
 * @version 1.1
 *
 * @copyright Copyright © HANGZHOU 2022 Tuya Inc. All rights reserved.
 *          LN882H platform adaptation (local-only).
 */
#ifndef __COLINK_RF433_DRV_H
#define __COLINK_RF433_DRV_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "hal/hal_gpio.h"

/***********************************************************
*************************macro define***********************
***********************************************************/
/* 设备 433M 遥控器配置 */
typedef struct {
    uint32_t   freq_min;    /* 基础脉冲周期 us，需 > 200 */
    uint32_t   gpio_port;   /* GPIOA_BASE / GPIOB_BASE */
    gpio_pin_t gpio_pin;    /* GPIO_PIN_n，433 接收 Data 脚 */
} REMOTE_DRV_S;

/* 遥控码接收回调：参数为 3 字节地址码拼成的 24bit 值 */
typedef void (*remote_recv_handle)(uint32_t addr);

/***********************************************************
*************************function define********************
***********************************************************/

/**
 * @brief rf433 遥控器驱动初始化
 *        内部使用 TIMER0 做 50us 周期 GPIO 采样解码
 *
 * @param[in] p_remote 遥控器配置结构体指针
 * @param[in] func     接收成功回调
 * @return 0 成功，非 0 失败
 */
int colink_remote_driver_init(REMOTE_DRV_S *p_remote, remote_recv_handle func);

/**
 * @brief 设置长按过滤时间：遥控码不变时，这段时间内不重复触发回调
 * @param[in] filter_time 过滤时间 ms，0=收到即触发；默认 300ms
 */
void colink_remote_driver_set_filter_time(uint32_t filter_time);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __COLINK_RF433_DRV_H */

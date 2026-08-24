/**
 * @file colink_remote_control.h
 * @brief 风扇灯BLE遥控器控制
 *
 * 遥控器BLE广播 -> 静态库解析 -> 本模块转换为控制属性:
 *   - 属性经UART下发MCU (数据源标记 COLINK_CMD_SRC_REM_CTL), 不改本地状态
 *   - MCU执行后IND_REQ回显状态, 由串口接收路径同步云端APP
 */

#ifndef COLINK_REMOTE_CONTROL_H
#define COLINK_REMOTE_CONTROL_H

#include "osal/osal.h"
#include <stdint.h>

#define COLINK_REMOTE_SCAN_DATA_QUE     32  /* 扫描数据背压计数上限 */
#define COLINK_REMOTE_DEV_MAX           5   /* 最多绑定的遥控器个数, 超出则覆盖最早绑定的 */

enum {
    COLINK_REMOTE_MSG_STUDY = 0,    /* 进入学习模式 */
    COLINK_REMOTE_MSG_SCAN_RPT,     /* BLE扫描数据上报(静态库解析) */
    COLINK_REMOTE_MSG_DELAY_ACT,    /* 延时开/翻转动作到期执行 */

    COLINK_REMOTE_MSG_MAX,
};

/**
 * @brief 已绑定遥控器信息
 *
 * 静态库协议通过 addr+group 标识一台遥控器在当前分组下的身份，
 * 学习时记录，控制时需两者均匹配才执行。
 */
typedef struct {
    uint8_t  en;        /* 绑定有效标志 */
    uint8_t  group;     /* 绑定时的分组号 */
    uint16_t rsv;
    uint32_t addr;      /* 遥控器唯一地址码 */
} remote_dev_t;

/**
 * @brief 延时开/翻转动作配置
 *
 * 遥控器延时关闭走MCU倒计时属性(0x9D~0xA0)，APP可见倒计时；
 * 延时开/翻转无对应倒计时语义，由本地软件定时器到期后执行。
 */
typedef struct {
    uint8_t en;         /* 有待执行的延时动作 */
    uint8_t act;        /* 动作: 0x00关 0x01开 0x02翻转 */
    uint8_t target;     /* 目标: 0x00风扇 0x01灯 0x02风扇+灯 */
    uint8_t rsv;
} remote_delay_cfg_t;

typedef struct {
    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;               /* 学习模式超时定时器 */
    OS_Timer_t delay_timer;         /* 延时开/翻转定时器 */
    remote_delay_cfg_t delay_cfg;

    uint8_t remote_dev_num;         /* 已绑定遥控器数量 */
    remote_dev_t remote[COLINK_REMOTE_DEV_MAX];

    uint8_t study_en;               /* 学习模式标志 */
    uint16_t scam_data_count;       /* 在队列中的扫描数据计数(背压) */
} COLINK_REMOTE_DRIVER_ADAPTER;

void colink_remote_control_init(void);

COLINK_REMOTE_DRIVER_ADAPTER *colink_remote_get_info(void);
void colink_remote_msg_send(uint16_t msg_id, void *msg, uint16_t length);

#endif

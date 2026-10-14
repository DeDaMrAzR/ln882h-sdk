/**
 * @file colink_rf433_app.h
 * @brief 433 遥控器应用层组件，LN882H/colink 适配版（仅本地功能）
 * @version 1.2
 *
 * 说明：本版本只实现本地功能——433 解码、本地学习/列表（ln_kv 持久化）、
 *       收到匹配遥控码后通过回调控制插座。云端上报（原 Tuya DP）为 TODO 桩。
 *
 * @copyright Copyright © HANGZHOU 2020 Tuya Inc. All rights reserved.
 *          LN882H platform adaptation (local-only).
 */
#ifndef __COLINK_RF433_APP_H
#define __COLINK_RF433_APP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "colink_rf433_drv.h"


/***********************************************************
*************************micro define***********************
***********************************************************/
typedef uint32_t REMOTE_MODE_E;
#define REMOTE_MODE_NONE      0 /* 433遥控器 - 列表空 */
#define REMOTE_MODE_ADD       1 /* 433遥控器 - 添加设备(APP下发，本地版未实现) */
#define REMOTE_MODE_ADD_LOCAL 2 /* 433遥控器 - 本地添加设备 */
#define REMOTE_MODE_DETECT    3 /* 433遥控器 - 接受模式 */
#define REMOTE_END            4 /* 433遥控器初始化 */

// 控制命令
typedef enum {
    REMOTE_CTRL_NONE = 0x00,  // 无动作
    REMOTE_CTRL_CLOSE = 0x01, // 关闭通道
    REMOTE_CTRL_OPEN = 0x02,  // 打开通道
    REMOTE_CTRL_TRIG = 0x03,  // 翻转通道
} REMOTE_CTRL_CMD;

// 控制命令组：控制通道+命令
typedef struct {
    uint8_t          ctrl_ch;     // 控制的通道 (0..3)
    REMOTE_CTRL_CMD  cmd;         // 控制命令
} REMOTE_CTRL_S;

// 遥控器控制回调函数，p_ctrl是命令组结构体，num为命令组数量；
typedef void (*REMOTE_CTRL_CALLBACK)(REMOTE_CTRL_S *p_ctrl, uint8_t num);

// 遥控器配对状态
typedef enum {
    STAT_DEFAULT = 0,    // 默认状态
    STAT_PAIRING_APP,    // APP正在配对
    STAT_PAIRING_LOCAL,  // 本地正在配对
    STAT_CANCEL,         // 配对取消
    STAT_PAIR_OK,        // 配对成功
    STAT_PAIR_TIMEOUT,   // 配对超时
    STAT_DEV_DELETE,     // 遥控器本地解绑
    STAT_RECV_SUCCESS,   // 接受遥控器成功
    STAT_RECV_NOT_EXIST, // 接受遥控器成功，但是遥控码不存在列表中
} REMOTE_STAT_E;

// 状态回调
typedef void (*REMOTE_STAT_CALLBACK)(REMOTE_STAT_E);

/***********************************************************
*************************function define********************
***********************************************************/

/**
 * @brief rf433遥控器初始化（本地版）
 *        频率/引脚取自 ELEC_REMOTE_RF433_FREQ_MIN / ELEC_REMOTE_RF433_PIN；
 *        控制回调内置为默认插座控制(colink_plug_msg_send)。
 *
 * @param is_prod_mode 是否为产测模式（产测模式下收到码直接翻转通道0）
 * @return void
 */
void colink_rf433_init(REMOTE_DRV_S *remote_cfg, uint8_t is_prod_mode);

/**
 * @brief 遥控器接受消息处理函数（云端 DP 入口，本地版暂为桩）
 *        只对增加dp和dp列表进行处理
 * @param dpid dp点
 * @param p_data 16进制的原数据
 * @param num 数据个数
 * @return void
 */
void colink_rf433_msg_proc(uint8_t dpid, uint8_t *p_data, uint32_t num);

/**
 * @brief 本地添加按键或者退出配置
 *        通过本地总控按键进入添加模式，再按下退出添加模式返回到检测模式
 * @param ch 通道
 * @return void
 */
void colink_rf433_local_mode_config(uint8_t ch);

/**
 * @brief 清空遥控器所有存储数据
 * @return 0 成功
 */
int colink_rf433_delete_all_data(void);

/**
 * @brief 上报遥控器列表参数（云端，本地版暂为桩）
 * @return 0 成功
 */
int colink_rf433_upload_list_data(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* __COLINK_RF433_APP_H */

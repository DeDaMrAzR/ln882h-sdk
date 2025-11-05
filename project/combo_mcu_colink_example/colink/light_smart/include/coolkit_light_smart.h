#ifndef __COOLKIT_LIGHT_SMART_H__
#define __COOLKIT_LIGHT_SMART_H__
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>

#define LIGHT_SMART_ERROR_CODE_SUCCESS                  (0)
#define LIGHT_SMART_ERROR_CODE_NOT_INITIALIZED          (-1)
#define LIGHT_SMART_ERROR_CODE_INIT_FAILED              (-2)
#define LIGHT_SMART_ERROR_CODE_INVALID_PARAMETER        (-3)
#define LIGHT_SMART_ERROR_CODE_CRC_ERROR                (-4)

/**
 * 轻智能协议封装
 */
typedef struct
{
    uint8_t type;       /**< 表示受控设备类，0x01-灯，0x02-风扇，0x05-开关，其他-预留 */
    uint8_t version;    /**< 协议版本，当前为0 */
    uint8_t count;      /**< 流水号，每次发送指令+1，可用于过滤重包 */
    uint32_t addr;      /**< 遥控器唯一地址码 */
    uint8_t group;      /**< 分组号，本项目不关心 */
    uint8_t cmd;        /**< 指令ID */
    uint8_t param[6];   /**< 指令参数 */
} FrameContent;

/**
 * @brief coolkit 指令解析回调函数。当库成功解析出一条有效的指令后，将通过此回调函数通知应用层。
 * 
 * @param ● cmd: [IN] 指向已解析的 FrameContent 结构体指针。应用层在此函数中处理所有业务逻辑。
 */
typedef void (*lightSmartCmdCallBack)(FrameContent * cmd);

/**
 * @brief coolkit 轻智能协议解析
 * 
 * @param  data: [IN] 原始BLE广播数据的指针。
 * @param  len: [IN] 原始数据的长度，不能超过31字节。
 * @return int8_t 解析结果，详见 LIGHT_SMART_ERROR_CODE_* 定义
 */
int8_t coolkitLightSmartCmdParse(uint8_t *data, uint32_t len);

/**
 * @brief 轻智能2.4G初始化
 * 
 * @par 描述：
 * 必须首先调用
 * 
 * @param callback [IN] 应用层实现的指令处理回调函数指针，详见 lightSmartCmdCallBack 定义
 *
 * @retval 0: 初始化成功。
 *  -1: 初始化失败（例如，传入的回调函数指针为NULL）。
 */
int32_t coolkitLightSmartInit(lightSmartCmdCallBack callback);

/**
 * @brief 轻智能2.4G模块反初始化
 * 
 * @par 描述：
 * 
 * @param 无
 *
 * @retval 无
 */
void coolkitLightSmartDeinit(void);

#endif /** __COOLKIT_LIGHT_SMART_H__ */

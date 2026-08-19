#ifndef COOLKIT_LIGHT_SMART_H
#define COOLKIT_LIGHT_SMART_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    uint8_t type;       /* 设备类型标识 */
    uint8_t version;    /* 协议版本字段 */
    uint32_t addr;      /* 遥控器唯一地址码 */
    uint8_t group;      /* 分组号 */
    uint8_t cmd;        /* 指令码 */
    uint8_t param[6];   /* 指令参数，顺序为 Byte5~Byte0 */
} FrameContent;

typedef void (*lightSmartCmdCallBack)(FrameContent *cmd);

/*
 * 初始化静态库解析模块并注册指令回调。
 * 参数：
 *  callback: [IN] 应用层实现的指令处理回调函数指针。
 * 返回值：
 *   0：成功
 *  -1：参数非法（回调为空）
 * 注意：需要首先调用
 */
int32_t coolkitLightSmartInit(lightSmartCmdCallBack callback);

/*
 * 解析 BLE 广播 payload 数据。
 * 参数:
 *   data: [IN] 原始BLE广播数据的指针。其数据内容为BLE Advdata，最大31字节
 *   len: [IN] 原始数据的长度，不能超过31
 * 返回值：
 *   0：解析成功，或重复包被过滤
 *  -1：参数非法
 *  -2：模块未初始化
 *  -3：帧无效（格式/解密/CRC 校验失败）
 * NOTE: 该函数在sdk ble scan回调中调用
 */
int8_t coolkitLightSmartCmdParse(uint8_t *data, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* COOLKIT_LIGHT_SMART_H */

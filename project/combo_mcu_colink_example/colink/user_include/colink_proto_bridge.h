/**
 * @file colink_proto_bridge.h
 * @brief 协议桥接层 - 优化版
 * 
 * 优化设计：
 * 1. JSON字符串 -> device_status_t (JSON结构体)
 * 2. device_status_t <-> serial_device_status_t (直接结构体转换)
 * 3. serial_device_status_t -> serial_attribute_t (串口属性)
 * 
 * 避免重复解析JSON，提高转换效率
 * 
 * @author CodeBuddy
 * @date 2026-07-02 (优化: 2026-07-03)
 */

#ifndef COLINK_PROTO_BRIDGE_H
#define COLINK_PROTO_BRIDGE_H

#include "colink_net_proto.h"
#include "colink_uart_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========== 核心转换函数 ========== */

/**
 * @brief 将JSON设备状态结构体转换为串口设备状态结构体
 * @param json_status JSON设备状态指针
 * @param serial_status 串口设备状态指针（输出）
 * @return 0:成功, -1:失败
 */
int bridge_json_status_to_serial_status(const device_status_t *json_status,
                                        serial_device_status_t *serial_status);

/**
 * @brief 将串口设备状态结构体转换为JSON设备状态结构体
 * @param serial_status 串口设备状态指针
 * @param json_status JSON设备状态指针（输出）
 * @return 0:成功, -1:失败
 */
int bridge_serial_status_to_json_status(const serial_device_status_t *serial_status,
                                        device_status_t *json_status);

/* ========== 完整流程封装 ========== */

/**
 * @brief 完整流程1：JSON字符串 -> 串口帧
 *        用于：接收到云端命令，转换为串口帧发送给MCU
 * 
 * @param json_str JSON字符串（来自云端/APP）
 * @param frame 串口帧指针（输出，可直接发送）
 * @param tseq 交易序列号
 * @return 0:成功, -1:失败
 */
int bridge_json_to_serial_frame(const char *json_str, 
                                serial_frame_t *frame,
                                uint8_t tseq);

/**
 * @brief 完整流程2：串口属性 -> JSON字符串
 *        用于：接收到MCU上报，转换为JSON状态上报给云端
 * 
 * @param attrs 串口属性列表（来自MCU）
 * @param attr_count 属性数量
 * @param json_str JSON字符串缓冲区（输出）
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int bridge_serial_attrs_to_json_string(const serial_attribute_t *attrs,
                                       int attr_count,
                                       char *json_str,
                                       size_t buf_size);

/**
 * @brief 完整流程3：串口帧 -> JSON字符串
 *        用于：解析接收到的串口帧，转换为JSON上报
 * 
 * @param frame_data 串口帧数据
 * @param frame_len 帧长度
 * @param json_str JSON字符串缓冲区（输出）
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int bridge_serial_frame_to_json_string(const uint8_t *frame_data,
                                       uint8_t frame_len,
                                       char *json_str,
                                       size_t buf_size);

/* ========== 辅助函数 ========== */

/**
 * @brief 将串口设备状态转换为属性列表（用于构建串口帧）
 * @param serial_status 串口设备状态指针
 * @param attrs 属性列表缓冲区（输出）
 * @param max_attrs 最大属性数量
 * @return 实际属性数量, -1:失败
 */
int bridge_serial_status_to_attrs(const serial_device_status_t *serial_status,
                                  serial_attribute_t *attrs,
                                  int max_attrs);

/**
 * @brief 将串口属性列表转换为设备状态（用于解析接收到的属性）
 * @param attrs 属性列表
 * @param attr_count 属性数量
 * @param serial_status 串口设备状态指针（输出）
 * @return 0:成功, -1:失败
 */
int bridge_serial_attrs_to_status(const serial_attribute_t *attrs,
                                  int attr_count,
                                  serial_device_status_t *serial_status);

/**
 * @brief 打印转换映射信息（调试用）
 */
void bridge_print_mapping_info(void);

#ifdef __cplusplus
}
#endif

#endif /* COLINK_PROTO_BRIDGE_H */

/**
 * @file colink_uart_driver.h
 * @brief 串口驱动模块 - 与 colink_uart_proto 协议层绑定
 * 
 * 功能：
 * - UART 初始化（波特率 9600, 8N1）
 * - 串口数据收发
 * - 接收数据帧解析（调用 colink_uart_proto 协议层）
 * - 发送数据帧构建（调用 colink_uart_proto 协议层）
 * 
 * @author CodeBuddy
 * @date 2026-07-06
 */

#ifndef __COLINK_UART_DRIVER_H__
#define __COLINK_UART_DRIVER_H__

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "colink_uart_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========== 串口配置 ========== */
#define COLINK_UART_PORT              SER_PORT_UART1           /**< 使用 UART1 与 MCU 通讯（需先释放 AT 模块占用） */
#define COLINK_UART_BAUDRATE          9600                     /**< 波特率 9600 */
#define COLINK_UART_RX_BUF_SIZE       512                      /**< 接收缓冲区大小 */
#define COLINK_UART_TX_BUF_SIZE       512                      /**< 发送缓冲区大小 */

/* ========== 接收处理任务配置 ========== */
#define COLINK_UART_RX_RING_SIZE      1024                     /**< 硬件中断到任务的环形缓冲区大小 */
#define COLINK_UART_TASK_STACK_SIZE   (2 * 1024)               /**< 接收处理任务栈大小 */

/* ========== 接收状态机 ========== */
typedef enum {
    UART_RX_STATE_IDLE = 0,         /**< 空闲，等待帧头 */
    UART_RX_STATE_HEADER,           /**< 接收帧头 */
    UART_RX_STATE_LENGTH,           /**< 接收长度 */
    UART_RX_STATE_DATA,             /**< 接收数据 */
    UART_RX_STATE_COMPLETE,         /**< 接收完成 */
} uart_rx_state_t;

/* ========== 回调函数类型 ========== */

/**
 * @brief 接收到完整串口帧的回调
 * @param frame 解析后的串口帧指针
 */
typedef void (*uart_frame_recv_callback_t)(serial_frame_t *frame);

/**
 * @brief MCU 主动上报属性变更的回调（MCU→Cloud）
 * 
 * 当接收到 MCU 的 IND_REQ 帧时触发，传入变化的属性列表。
 * 回调中负责将属性同步到 JSON 层状态、检测变化、构建最小 JSON 并调用 colinkSendUpdate。
 * 
 * @param attrs 变化的属性列表（来自 MCU 上报）
 * @param attr_count 属性数量
 */
typedef void (*uart_cloud_report_cb_t)(const serial_attribute_t *attrs, uint8_t attr_count);

/* ========== API 函数声明 ========== */

/**
 * @brief 初始化串口驱动
 * 
 * 先释放 AT 模块对 UART1 的占用，然后重新初始化 UART1，波特率 9600，8 数据位，无校验，1 停止位。
 * 创建独立的接收处理任务，硬件中断只负责将数据写入环形缓冲区，协议解析在任务中完成。
 * 注册接收回调函数，用于处理接收到的完整帧。
 * 
 * @param recv_cb 接收到完整帧时的回调函数
 * @return 0:成功, -1:失败
 */
int colink_uart_driver_init(uart_frame_recv_callback_t recv_cb);

/**
 * @brief 反初始化串口驱动
 * @return 0:成功, -1:失败
 */
int colink_uart_driver_deinit(void);

/**
 * @brief 通过串口发送帧数据
 * 
 * 调用 colink_uart_proto 的 serial_build_frame 构建帧后发送。
 * 
 * @param frame 待发送的串口帧（需要已填充 opcode、tseq、attrs 等字段）
 * @return 实际发送的字节数，<0 表示失败
 */
int colink_uart_send_frame(serial_frame_t *frame);

/**
 * @brief 通过串口发送原始数据
 * @param data 数据缓冲区
 * @param len 数据长度
 * @return 实际发送的字节数，<0 表示失败
 */
int colink_uart_send_data(const uint8_t *data, uint16_t len);

/**
 * @brief 串口接收数据处理（在接收处理任务中调用）
 * 
 * 逐字节喂入数据，内部状态机自动解析帧。
 * 解析到完整帧后调用注册的回调函数。
 * 
 * @param byte 接收到的字节
 */
void colink_uart_process_byte(uint8_t byte);

/**
 * @brief 获取当前设备状态
 * @return 设备状态指针
 */
serial_device_status_t *colink_uart_get_status(void);

/**
 * @brief 更新并上报设备状态变更
 * 
 * 当本地状态变化时调用，将状态通过串口上报给 WIFI 模块。
 * 
 * @param status 新的设备状态
 * @return 0:成功, -1:失败
 */
int colink_uart_report_status(const serial_device_status_t *status);

/**
 * @brief 处理接收到的串口帧
 * 
 * 根据 opcode 分发处理：
 * - SET_REQ: 解析属性，更新状态，发送 SET_RSP 应答
 * - SET_RSP: 处理应答（可选调用 cloud_report_cb 确认状态）
 * - IND_REQ: 解析属性，更新状态，调用 cloud_report_cb 上报云端
 * - IND_CFM: 处理确认
 * 
 * @param frame 接收到的帧
 */
void colink_uart_handle_frame(serial_frame_t *frame);

/**
 * @brief 注册云上报回调（MCU→Cloud）
 * 
 * 当 MCU 通过 IND_REQ 主动上报属性变更时，驱动层更新本地状态后调用此回调。
 * 回调负责将属性变更同步到 JSON 层并通过 colinkSendUpdate 上报云端。
 * 
 * @param cb 云上报回调函数，传 NULL 取消注册
 */
void colink_uart_set_cloud_report_cb(uart_cloud_report_cb_t cb);

/**
 * @brief 发送 SET_REQ 帧（带属性列表）
 * 
 * 封装 TSEQ 获取、帧创建和发送。用于网络层下发指令到 MCU。
 * 
 * @param attrs 属性列表
 * @param attr_count 属性数量
 * @return 0:成功, -1:失败
 */
int colink_uart_send_set_attrs(const serial_attribute_t *attrs, uint8_t attr_count, uint8_t type);

/**
 * @brief 获取串口是否已初始化
 * @return true:已初始化, false:未初始化
 */
bool colink_uart_is_inited(void);

#ifdef __cplusplus
}
#endif

#endif /* __COLINK_UART_DRIVER_H__ */

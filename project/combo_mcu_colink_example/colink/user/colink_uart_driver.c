/**
 * @file colink_uart_driver.c
 * @brief 串口驱动实现 - 9600 波特率，与 colink_uart_proto 协议层绑定
 */

#include "colink_uart_driver.h"

#include "serial.h"
#include "serial_hw.h"
#include "ln_at.h"

#include <string.h>

/* ========== 全局变量 ========== */
static Serial_t            g_uart_serial;                      /**< 串口句柄 */
static bool                g_uart_inited = false;              /**< 是否已初始化 */
static uint8_t             g_tseq = 0;                         /**< 交易序列号 */

/* 接收缓冲区 */
static uint8_t             g_rx_buffer[COLINK_UART_RX_BUF_SIZE];  /**< 接收原始数据缓冲 */
static uint16_t            g_rx_index = 0;                     /**< 当前接收索引 */

/* 接收状态机 */
static uart_rx_state_t     g_rx_state = UART_RX_STATE_IDLE;    /**< 当前接收状态 */
static uint8_t             g_rx_frame_len = 0;                 /**< 当前帧预期总长度 */
static uint8_t             g_rx_payload_len = 0;               /**< 当前帧 payload 长度 */

/* 回调 */
static uart_frame_recv_callback_t g_frame_recv_cb = NULL;      /**< 帧接收回调 */

/* 设备状态 */
static serial_device_status_t g_device_status;                 /**< 当前设备状态 */

/* ========== 内部函数声明 ========== */
static void uart_rx_callback(void);
static uint8_t get_next_tseq(void);

/* ========== 日志宏（若无外部定义则使用 printf） ========== */
#ifndef Log_i
#include <stdio.h>
#define Log_i(fmt, ...) printf(fmt, ##__VA_ARGS__)
#endif

/* ========== 串口接收回调（中断上下文） ========== */

/**
 * @brief 串口接收中断回调
 * 
 * 从硬件 FIFO 中读取数据，逐字节喂入状态机解析。
 */
static void uart_rx_callback(void)
{
    uint8_t byte;

    /* 从串口 FIFO 中读取所有可用数据 */
    while (serial_read(&g_uart_serial, &byte, 1) == 1) {
        colink_uart_process_byte(byte);
    }
}

/* ========== TSEQ 管理 ========== */

/**
 * @brief 获取下一个交易序列号
 */
static uint8_t get_next_tseq(void)
{
    g_tseq++;
    if (g_tseq == 0) {
        g_tseq = 1;  /* 跳过 0 */
    }
    return g_tseq;
}

/* ========== 公共 API 实现 ========== */

/**
 * @brief 初始化串口驱动
 * 
 * 先释放 AT 模块（ln_at_transfer）对 UART1 的占用，然后用 9600 波特率重新初始化 UART1。
 */
int colink_uart_driver_init(uart_frame_recv_callback_t recv_cb)
{
    if (g_uart_inited) {
        Log_i("[UART] already initialized\n");
        return 0;
    }

    Log_i("[UART] initializing UART%d, baudrate=%d\n", COLINK_UART_PORT, COLINK_UART_BAUDRATE);

    /*
     * Step 1: 释放 AT 模块对 UART1 的占用
     * AT 模块在 ln_at_init() 时初始化了 UART1 作为控制台，
     * 这里需要先将其 deinit，释放 UART1 硬件资源。
     */
    {
        ln_at_server_t *at_server = ln_at_server_get();
        if (at_server != NULL && at_server->transfer != NULL) {
            if (at_server->transfer->deinit != NULL) {
                Log_i("[UART] deinit AT transfer to release UART1\n");
                at_server->transfer->deinit();
            }
        }
    }

    /* 注册接收回调 */
    g_frame_recv_cb = recv_cb;

    /* 初始化设备状态 */
    serial_init_status(&g_device_status);

    /* 重置接收状态 */
    g_rx_index = 0;
    g_rx_state = UART_RX_STATE_IDLE;
    memset(g_rx_buffer, 0, sizeof(g_rx_buffer));

    /* 重新初始化串口硬件 (UART1, 9600) */
    serial_init(&g_uart_serial, COLINK_UART_PORT, COLINK_UART_BAUDRATE, uart_rx_callback);

    g_uart_inited = true;

    Log_i("[UART] initialized successfully\n");
    return 0;
}

/**
 * @brief 反初始化串口驱动
 */
int colink_uart_driver_deinit(void)
{
    if (!g_uart_inited) {
        return 0;
    }

    serial_deinit(&g_uart_serial);

    g_uart_inited = false;
    g_frame_recv_cb = NULL;
    g_rx_index = 0;
    g_rx_state = UART_RX_STATE_IDLE;

    Log_i("[UART] deinitialized\n");
    return 0;
}

/**
 * @brief 通过串口发送帧数据
 */
int colink_uart_send_frame(serial_frame_t *frame)
{
    if (!g_uart_inited || frame == NULL) {
        return -1;
    }

    /* 构建帧 */
    if (serial_build_frame(frame) != 0) {
        Log_i("[UART] build frame failed\n");
        return -1;
    }

    /* 发送帧数据 */
    return colink_uart_send_data(frame->frame_data, frame->frame_len);
}

/**
 * @brief 通过串口发送原始数据
 */
int colink_uart_send_data(const uint8_t *data, uint16_t len)
{
    if (!g_uart_inited || data == NULL || len == 0) {
        return -1;
    }

    int ret = serial_write(&g_uart_serial, data, len);

#if 0  /* 调试日志 */
    Log_i("[UART] TX %d bytes: ", ret);
    for (int i = 0; i < ret; i++) {
        Log_i("%02X ", data[i]);
    }
    Log_i("\n");
#endif

    return ret;
}

/**
 * @brief 串口接收数据处理（逐字节状态机）
 * 
 * 帧格式：
 * | 帧头(2B, 0xAA55) | 长度(1B) | Opcode(1B) | TSEQ(1B) | Attrs(NB) | 校验和(1B) |
 */
void colink_uart_process_byte(uint8_t byte)
{
    switch (g_rx_state) {
        case UART_RX_STATE_IDLE:
            /* 等待帧头第一个字节 0x55 */
            if (byte == 0x55) {
                g_rx_buffer[0] = byte;
                g_rx_index = 1;
                g_rx_state = UART_RX_STATE_HEADER;
            }
            break;

        case UART_RX_STATE_HEADER:
            /* 等待帧头第二个字节 0xAA */
            if (byte == 0xAA) {
                g_rx_buffer[1] = byte;
                g_rx_index = 2;
                g_rx_state = UART_RX_STATE_LENGTH;
            } else {
                /* 帧头错误，回到空闲状态 */
                g_rx_state = UART_RX_STATE_IDLE;
                if (byte == 0x55) {
                    /* 可能是新的帧头 */
                    g_rx_buffer[0] = byte;
                    g_rx_index = 1;
                    g_rx_state = UART_RX_STATE_HEADER;
                }
            }
            break;

        case UART_RX_STATE_LENGTH:
            /* 接收长度字节 */
            g_rx_payload_len = byte;
            g_rx_frame_len = 2 + g_rx_payload_len;  /* 帧头(2) + payload */
            
            if (g_rx_payload_len == 0 || g_rx_frame_len > COLINK_UART_RX_BUF_SIZE) {
                /* 长度非法 */
                Log_i("[UART] invalid frame length: %d\n", g_rx_payload_len);
                g_rx_state = UART_RX_STATE_IDLE;
                break;
            }
            
            g_rx_buffer[g_rx_index++] = byte;
            g_rx_state = UART_RX_STATE_DATA;
            break;

        case UART_RX_STATE_DATA:
            /* 接收剩余数据 */
            g_rx_buffer[g_rx_index++] = byte;
            
            if (g_rx_index >= g_rx_frame_len) {
                g_rx_state = UART_RX_STATE_COMPLETE;
            }
            break;

        case UART_RX_STATE_COMPLETE:
        default:
            /* 不应到达这里，重置 */
            g_rx_state = UART_RX_STATE_IDLE;
            break;
    }

    /* 帧接收完成，进行解析 */
    if (g_rx_state == UART_RX_STATE_COMPLETE) {
        serial_frame_t frame;
        serial_init_frame(&frame);

        /* 调用协议层解析帧 */
        if (serial_parse_frame(g_rx_buffer, g_rx_frame_len, &frame) == 0) {
#if 0  /* 调试日志 */
            Log_i("[UART] RX frame OK: opcode=0x%02X, tseq=%d, attrs=%d\n",
                   frame.opcode, frame.tseq, frame.attr_count);
            serial_print_frame(&frame);
#endif
            /* 处理帧 */
            colink_uart_handle_frame(&frame);

            /* 调用用户注册的回调 */
            if (g_frame_recv_cb) {
                g_frame_recv_cb(&frame);
            }
        } else {
            Log_i("[UART] frame parse failed\n");
        }

        /* 重置状态机，准备接收下一帧 */
        g_rx_index = 0;
        g_rx_state = UART_RX_STATE_IDLE;
    }
}

/**
 * @brief 获取当前设备状态
 */
serial_device_status_t *colink_uart_get_status(void)
{
    return &g_device_status;
}

/**
 * @brief 更新并上报设备状态变更
 */
int colink_uart_report_status(const serial_device_status_t *status)
{
    if (!g_uart_inited || status == NULL) {
        return -1;
    }

    /* 更新本地状态 */
    memcpy(&g_device_status, status, sizeof(serial_device_status_t));

    /* 构建上报帧 */
    serial_frame_t frame;
    uint8_t tseq = get_next_tseq();

    if (serial_create_status_report(&frame, tseq, status) != 0) {
        Log_i("[UART] create status report failed\n");
        return -1;
    }

    Log_i("[UART] report status, tseq=%d\n", tseq);
    return colink_uart_send_frame(&frame);
}

/**
 * @brief 处理接收到的串口帧
 */
void colink_uart_handle_frame(serial_frame_t *frame)
{
    if (frame == NULL) {
        return;
    }

    switch (frame->opcode) {
        case OPCODE_SET_REQ:
            /* WIFI -> MCU: 写属性或执行动作 */
            Log_i("[UART] RX SET_REQ, tseq=%d, attrs=%d\n", 
                   frame->tseq, frame->attr_count);

            /* 解析属性到设备状态 */
            serial_parse_attrs_to_status(frame->attrs, frame->attr_count, &g_device_status);

            /* 发送 SET_RSP 应答 */
            {
                serial_frame_t rsp_frame;
                if (serial_create_set_rsp(&rsp_frame, frame->tseq, ERR_SUCCESS) == 0) {
                    colink_uart_send_frame(&rsp_frame);
                }
            }
            break;

        case OPCODE_IND_CFM:
            /* WIFI -> MCU: 确认 */
            Log_i("[UART] RX IND_CFM, tseq=%d\n", frame->tseq);
            break;

        default:
            Log_i("[UART] unknown opcode: 0x%02X\n", frame->opcode);
            break;
    }
}

/**
 * @brief 获取串口是否已初始化
 */
bool colink_uart_is_inited(void)
{
    return g_uart_inited;
}

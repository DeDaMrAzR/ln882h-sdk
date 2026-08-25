/**
 * @file colink_uart_driver.c
 * @brief 串口驱动实现 - 9600 波特率，与 colink_uart_proto 协议层绑定
 */

#include "colink_uart_driver.h"

#include "colink_net_proto.h"

#include "usr_ctrl.h"

#include "serial.h"
#include "serial_hw.h"
#include "ln_at.h"
#include "ln_utils.h"
#include "osal/osal.h"

#include <string.h>

/* ========== 全局变量 ========== */
static Serial_t            g_uart_serial;                      /**< 串口句柄 */
static bool                g_uart_inited = false;              /**< 是否已初始化 */
static uint8_t             g_tseq = 0;                         /**< 交易序列号 */

/* 环形缓冲区（ISR -> 任务传递原始字节） */
static uint8_t             g_rx_ring_buf[COLINK_UART_RX_RING_SIZE];  /**< 环形缓冲区 */
static volatile uint16_t   g_rx_ring_head = 0;                 /**< 写入索引（ISR 上下文） */
static volatile uint16_t   g_rx_ring_tail = 0;                 /**< 读取索引（任务上下文） */

/* OS 对象 */
static void               *g_rx_sem = NULL;                    /**< 接收信号量 */
static void               *g_rx_task = NULL;                   /**< 接收处理任务句柄 */

/* 接收状态机 */
static uint8_t             g_rx_buffer[COLINK_UART_RX_BUF_SIZE];  /**< 接收原始数据缓冲 */
static uint16_t            g_rx_index = 0;                     /**< 当前接收索引 */
static uart_rx_state_t     g_rx_state = UART_RX_STATE_IDLE;    /**< 当前接收状态 */
static uint8_t             g_rx_frame_len = 0;                 /**< 当前帧预期总长度 */
static uint8_t             g_rx_payload_len = 0;               /**< 当前帧 payload 长度 */

/* 回调 */
static uart_frame_recv_callback_t g_frame_recv_cb = NULL;      /**< 帧接收回调 */
static uart_cloud_report_cb_t    g_cloud_report_cb = NULL;     /**< 云上报回调 */

/* 设备状态 */
static serial_device_status_t g_device_status;                 /**< 当前设备状态 */

/* ========== 内部函数声明 ========== */
static void uart_rx_callback(void);
static void colink_uart_rx_task(void *arg);
static uint8_t get_next_tseq(void);

/* ========== 串口接收回调（中断上下文） ========== */

/**
 * @brief 串口接收中断回调
 * 
 * 只从硬件 FIFO 读取数据写入环形缓冲区，不做协议解析。
 * 通过信号量通知接收处理任务消费数据。
 */
static void uart_rx_callback(void)
{
    uint8_t byte;
    uint16_t next_head;

    /* 从串口 FIFO 中读取所有可用数据，写入环形缓冲区 */
    while (serial_read(&g_uart_serial, &byte, 1) == 1) {
        next_head = (g_rx_ring_head + 1) % COLINK_UART_RX_RING_SIZE;
        if (next_head != g_rx_ring_tail) {
            /* 缓冲区未满，写入数据 */
            g_rx_ring_buf[g_rx_ring_head] = byte;
            g_rx_ring_head = next_head;
        }
        /* 缓冲区满则丢弃该字节 */
    }

    /* 通知处理任务有新数据 */
    if (g_rx_sem != NULL) {
        ln_at_sem_release(g_rx_sem);
    }
}

/**
 * @brief 接收处理任务
 * 
 * 等待信号量，从环形缓冲区读取数据，逐字节喂入状态机进行协议解析。
 * 所有协议层的处理（帧解析、应答、回调）都在此任务上下文中执行。
 */
static void colink_uart_rx_task(void *arg)
{
    LN_UNUSED(arg);

    while (1) {
        /* 等待信号量通知（ISR 写入数据后释放） */
        ln_at_sem_wait(g_rx_sem, LN_AT_WAIT_FOREVER);

        /* 从环形缓冲区读取所有可用数据，进行协议解析 */
        while (g_rx_ring_tail != g_rx_ring_head) {
            uint8_t byte = g_rx_ring_buf[g_rx_ring_tail];
            g_rx_ring_tail = (g_rx_ring_tail + 1) % COLINK_UART_RX_RING_SIZE;
            colink_uart_process_byte(byte);
        }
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
 * 创建信号量和独立的接收处理任务，硬件中断只负责将数据写入环形缓冲区。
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
    g_rx_ring_head = 0;
    g_rx_ring_tail = 0;
    memset(g_rx_ring_buf, 0, sizeof(g_rx_ring_buf));
    memset(g_rx_buffer, 0, sizeof(g_rx_buffer));

    /*
     * Step 2: 创建信号量（用于 ISR 通知接收处理任务）
     */
    g_rx_sem = ln_at_sem_create(0, COLINK_UART_RX_RING_SIZE);
    if (g_rx_sem == NULL) {
        Log_i("[UART] create sem failed\n");
        return -1;
    }

    /*
     * Step 3: 创建接收处理任务
     * 所有协议解析（状态机、帧解析、应答）都在此任务中完成，
     * 避免在硬件中断上下文中执行复杂操作。
     */
    g_rx_task = ln_at_task_create("UartRX",
                                  (void *)colink_uart_rx_task,
                                  NULL,
                                  OS_PRIORITY_BELOW_NORMAL,
                                  COLINK_UART_TASK_STACK_SIZE);
    if (g_rx_task == NULL) {
        Log_i("[UART] create rx task failed\n");
        ln_at_sem_delete(g_rx_sem);
        g_rx_sem = NULL;
        return -1;
    }

    /*
     * Step 4: 初始化串口硬件 (UART1, 9600)
     * ISR 会将数据写入环形缓冲区，由任务处理。
     */
    serial_init(&g_uart_serial, COLINK_UART_PORT, COLINK_UART_BAUDRATE, uart_rx_callback);

    g_uart_inited = true;

    Log_i("[UART] initialized successfully (ISR->ring buffer->task)\n");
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

    /* 先关闭串口硬件（停止产生中断） */
    serial_deinit(&g_uart_serial);

    /* 释放信号量唤醒任务，使其退出（信号量 wait 在 deinit 后会超时/失败） */
    if (g_rx_sem != NULL) {
        ln_at_sem_release(g_rx_sem);
    }

    /* 删除接收处理任务 */
    if (g_rx_task != NULL) {
        ln_at_task_delete(g_rx_task);
        g_rx_task = NULL;
    }

    /* 删除信号量 */
    if (g_rx_sem != NULL) {
        ln_at_sem_delete(g_rx_sem);
        g_rx_sem = NULL;
    }

    g_uart_inited = false;
    g_frame_recv_cb = NULL;
    g_rx_index = 0;
    g_rx_state = UART_RX_STATE_IDLE;
    g_rx_ring_head = 0;
    g_rx_ring_tail = 0;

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

#ifdef DEBUG_PROTO_RAW_DATA  /* 调试日志 */
    LOG(LOG_LVL_INFO, "[UART] TX %d bytes: ", ret);
    for (int i = 0; i < len; i++) {
        LOG(LOG_LVL_INFO, "%02X ", data[i]);
    }
    LOG(LOG_LVL_INFO, "\r\n");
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
    Log_i("[UART] RX sta %d,byte=%02x: ", g_rx_state, byte);

    switch (g_rx_state) {
        case UART_RX_STATE_IDLE:
            /* 等待帧头高字节 0xAA（大端序） */
            if (byte == 0xAA) {
                g_rx_buffer[0] = byte;
                g_rx_index = 1;
                g_rx_state = UART_RX_STATE_HEADER;
            }
            break;

        case UART_RX_STATE_HEADER:
            /* 等待帧头低字节 0x55（大端序） */
            if (byte == 0x55) {
                g_rx_buffer[1] = byte;
                g_rx_index = 2;
                g_rx_state = UART_RX_STATE_LENGTH;
            } else {
                /* 帧头错误，回到空闲状态 */
                g_rx_state = UART_RX_STATE_IDLE;
                if (byte == 0xAA) {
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
#ifdef DEBUG_PROTO_RAW_DATA  /* 调试日志 */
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

            /* 数据源判断: cloud源(0x00)不上报，remote(0x01)/LAN(0x02)需上报 */
            /* 提取数据源属性值，默认为cloud(不上报) */
            {
                uint8_t data_source = DATA_SRC_LONG_CONN;  // 默认cloud，不触发上报
                for (uint8_t i = 0; i < frame->attr_count; i++) {
                    if (frame->attrs[i].attr_id == ATTR_DATA_SOURCE && 
                        frame->attrs[i].param_len >= 1) {
                        data_source = frame->attrs[i].param[0];
                        break;
                    }
                }

                /* 仅当数据源为遥控器或局域网时，才同步变更到云端 */
                if (g_cloud_report_cb && data_source != DATA_SRC_LONG_CONN) {
                    Log_i("[UART] SET_REQ from source=%d, syncing to cloud\n", data_source);
                    g_cloud_report_cb(frame->attrs, frame->attr_count);
                }
            }
            break;

        case OPCODE_SET_RSP:
            /* MCU -> WIFI: 设置应答 */
            Log_i("[UART] RX SET_RSP, tseq=%d, attrs=%d\n",
                   frame->tseq, frame->attr_count);

            /*
             * 应答帧可携带执行后的属性状态(如总开关指令展开后的白光灯/彩光灯状态):
             * 更新串口层状态, 并经 colink_uart_attrs_to_cloud 同步JSON层与云端
             * (内部有diff对比, 无变化不会重复上报; 云端源的应答按协议不携带状态属性)
             */
            if (frame->attr_count > 0) {
                serial_parse_attrs_to_status(frame->attrs, frame->attr_count, &g_device_status);
                colink_uart_attrs_to_cloud(frame->attrs, frame->attr_count);
            }
            break;

        case OPCODE_IND_REQ:
            /* MCU -> WIFI: MCU 主动上报属性变更 */
            Log_i("[UART] RX IND_REQ, tseq=%d, attrs=%d\n", 
                   frame->tseq, frame->attr_count);

            /* 解析属性到设备状态 */
            serial_parse_attrs_to_status(frame->attrs, frame->attr_count, &g_device_status);

            /* 发送 IND_CFM 确认 */
            {
                serial_frame_t cfm_frame;
                if (serial_create_ind_cfm(&cfm_frame, frame->tseq, ERR_SUCCESS) == 0) {
                    colink_uart_send_frame(&cfm_frame);
                }
            }

            /* MCU 上报能力集(0x95~0x99)时更新 g_dev_cap，并在变化时重新上报云端 */
            colink_uart_attrs_to_capabilities(frame->attrs, frame->attr_count);
            colink_uart_attrs_to_cloud(frame->attrs, frame->attr_count);
            colink_uart_attrs_to_cmd(frame->attrs, frame->attr_count);

            /* 调用云上报回调：将 MCU 上报的变化同步到云端 */
            if (g_cloud_report_cb) {
                g_cloud_report_cb(frame->attrs, frame->attr_count);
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
 * @brief 发送 SET_REQ 帧（带属性列表）
 *
 * 当数据源非长连接（遥控器/局域网/BLE）时，在协议帧中附带
 * ATTR_DATA_SOURCE 以告知 MCU 数据来源（长连接源保持原帧格式不带该属性）。
 */
int colink_uart_send_set_attrs(const serial_attribute_t *attrs, uint8_t attr_count, uint8_t type)
{
    if (!g_uart_inited || attrs == NULL || attr_count == 0) {
        return -1;
    }

    /* 构建属性列表，可能需要追加 ATTR_DATA_SOURCE */
    const serial_attribute_t *attrs_to_send = attrs;
    uint8_t send_count = attr_count;
    serial_attribute_t ext_attrs[SERIAL_MAX_ATTRIBUTES + 1];  /* +1 为 DATA_SOURCE 预留 */

    if (type != COLINK_CMD_SRC_NET_UPD) {
        /* 非长连接数据源（遥控器/局域网/BLE），需附带数据源 */
        if (attr_count < SERIAL_MAX_ATTRIBUTES) {
            memcpy(ext_attrs, attrs, attr_count * sizeof(serial_attribute_t));
            ext_attrs[attr_count].attr_id   = ATTR_DATA_SOURCE;
            ext_attrs[attr_count].param_len = 1;
            ext_attrs[attr_count].param[0]  = type;
            attrs_to_send = ext_attrs;
            send_count = attr_count + 1;
            Log_i("[UART] appending ATTR_DATA_SOURCE=0x%02X\n", type);
        } else {
            Log_i("[UART] attr_count(%d) >= MAX, cannot append data_source\n", attr_count);
        }
    }

    serial_frame_t frame;
    uint8_t tseq = get_next_tseq();

    if (serial_create_set_req(&frame, tseq, attrs_to_send, send_count) != 0) {
        Log_i("[UART] create SET_REQ failed\n");
        return -1;
    }

    Log_i("[UART] send SET_REQ, tseq=%d, attrs=%d\n", tseq, send_count);
    return colink_uart_send_frame(&frame);
}

/**
 * @brief 获取串口是否已初始化
 */
bool colink_uart_is_inited(void)
{
    return g_uart_inited;
}

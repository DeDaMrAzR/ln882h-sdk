/**
 * @file colink_uart_proto.h
 * @brief 恒申五路六档风扇灯串口通讯协议实现
 * 
 * 串口参数：
 * - 波特率：9600
 * - 数据位：8
 * - 奇偶校验：无
 * - 停止位：1
 * - 数据流控：无
 * 
 * 帧格式：
 * | 帧头(2) | 长度(1) | Opcode(1) | TSEQ(1) | Attribute ID(1) | Parameter(N) | 校验值(1) |
 * 
 * @author CodeBuddy
 * @date 2026-07-02
 */

#ifndef COLINK_UART_PROTO_H
#define COLINK_UART_PROTO_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ========== 常量定义 ========== */
#define SERIAL_FRAME_HEADER       0xAA55
#define SERIAL_MAX_FRAME_LEN      256
#define SERIAL_MAX_ATTRIBUTES     10

/* ========== Opcode定义 ========== */
#define OPCODE_SET_REQ           0x03  // WIFI->MCU: 写属性或执行动作
#define OPCODE_SET_RSP           0x83  // MCU->WIFI: 应答
#define OPCODE_IND_REQ           0x07  // MCU->WIFI: 上报属性
#define OPCODE_IND_CFM           0x87  // WIFI->MCU: 确认

/* ========== Attribute ID定义 ========== */
#define ATTR_ERROR_CODE          0x00  // 错误码
#define ATTR_FIRMWARE_VER        0x01  // 固件版本
#define ATTR_NETWORK_STATE       0x02  // 网络状态
#define ATTR_SERIAL_FRAME        0x05  // 串口帧
#define ATTR_DELETE_DEVICE       0x07  // 删除设备
#define ATTR_DATA_SOURCE         0x08  // 数据源
#define ATTR_PROTOCOL_VER        0x09  // 协议版本号
#define ATTR_HEARTBEAT           0x0A  // 心跳
#define ATTR_PAIR_NETWORK        0x0B  // 配网
#define ATTR_TIME_INFO           0x0C  // 时间信息
#define ATTR_OPT_FEATURE         0x80  // 可选功能清单
#define ATTR_LIGHT_TOTAL_SW      0x81  // 灯总开关
#define ATTR_WHITE_LIGHT_SW      0x82  // 白光灯开关
#define ATTR_COLOR_LIGHT_SW      0x83  // 彩光灯开关
#define ATTR_FAN_SW              0x84  // 风扇开关
#define ATTR_WHITE_LIGHT_CFG     0x85  // 白光灯配置
#define ATTR_COLOR_LIGHT_CFG     0x86  // 彩光灯配置
#define ATTR_FADE_ON             0x87  // 开灯渐变
#define ATTR_FADE_OFF            0x88  // 关灯渐变
#define ATTR_FAN_SPEED           0x89  // 风速调节
#define ATTR_FAN_MODE            0x8A  // 风扇模式设置
#define ATTR_FAN_ROCK            0x8B  // 风扇摇头
#define ATTR_FAN_DIR             0x8C  // 风扇转向
#define ATTR_FAN_STARTUP         0x8D  // 风扇上电状态
#define ATTR_LIGHT_STARTUP       0x8E  // 灯上电状态
#define ATTR_SCENE_SWITCH        0x8F  // 情景切换
#define ATTR_SCENE_CONFIG        0x90  // 动态情景配置
#define ATTR_LIGHT_MODE          0x91  // 灯工作模式
#define ATTR_CT_STEP             0x92  // 色温/颜色步进控制
#define ATTR_BR_STEP             0x93  // 亮度步进控制
#define ATTR_DELAY_OFF           0x94  // 延时关闭（弃用）
#define ATTR_CAP_TOTAL           0x95  // 设备能力集-通用
#define ATTR_CAP_LIGHT           0x96  // 设备能力集-灯通用
#define ATTR_CAP_WHITE           0x97  // 设备能力集-白光专用
#define ATTR_CAP_COLOR           0x98  // 设备能力集-彩光专用
#define ATTR_CAP_FAN             0x99  // 设备能力集-风扇通用
#define ATTR_ANTI_THEFT          0x9A  // 防盗模式启停
#define ATTR_MUTE                0x9B  // 静音模式启停
#define ATTR_DND                 0x9C  // 勿扰模式启停
#define ATTR_LIGHT_COUNTDOWN_EN  0x9D  // 灯延时关闭功能启停
#define ATTR_LIGHT_COUNTDOWN     0x9E  // 灯延时关闭时长设置
#define ATTR_FAN_COUNTDOWN_EN    0x9F  // 风扇延时关闭功能启停
#define ATTR_FAN_COUNTDOWN       0xA0  // 风扇延时关闭时长设置
#define ATTR_TOTAL_SW            0xA1  // 设备总开关
#define ATTR_LIGHT_COUNTDOWN_LEFT 0xA2 // 灯延时关闭剩余时长
#define ATTR_FAN_COUNTDOWN_LEFT  0xA3  // 风扇延时关闭剩余时长

/* ========== 错误码定义 ========== */
#define ERR_SUCCESS              0x00  // 成功
#define ERR_UNSUPPORT_ATTR       0x01  // 不支持指定Attribute ID
#define ERR_TIMEOUT              0x02  // 操作超时
#define ERR_FRAME_LEN            0x03  // 帧长度错误
#define ERR_FRAME_CHECKSUM       0x04  // 帧校验错误
#define ERR_VERSION              0x05  // 版本不支持
#define ERR_OPCODE               0x06  // Opcode不支持
#define ERR_BUFFER_FULL          0x07  // 数据缓冲满

/* ========== 枚举定义 ========== */

/**
 * @brief 风扇模式
 */
typedef enum {
    FAN_MODE_COMFORT_SERIAL = 0,  // 舒适
    FAN_MODE_NATURE_SERIAL = 1,   // 自然
    FAN_MODE_MANUAL_SERIAL = 2,   // 手动
    FAN_MODE_SLEEP_SERIAL = 3     // 睡眠
} fan_mode_serial_t;

/**
 * @brief 风扇方向
 */
typedef enum {
    FAN_DIR_REVERSE_SERIAL = 0,   // 反转
    FAN_DIR_FORWARD_SERIAL = 1,   // 正转
    FAN_DIR_TOGGLE_SERIAL = 2     // 翻转
} fan_dir_serial_t;

/**
 * @brief 灯光模式
 */
typedef enum {
    LIGHT_MODE_WHITE_SERIAL = 0,  // 白光模式
    LIGHT_MODE_COLOR_SERIAL = 1,  // 彩光模式
    LIGHT_MODE_SCENE_SERIAL = 2,  // 情景模式
    LIGHT_MODE_WHITE_COLOR_SERIAL = 3  // 白光+彩光共存
} light_mode_serial_t;

/**
 * @brief 情景类型
 */
typedef enum {
    SCENE_BRIGHT_SERIAL = 0,      // 明亮
    SCENE_GOODNIGHT_SERIAL = 1,   // 晚安
    SCENE_READ_SERIAL = 2,        // 阅读
    SCENE_NIGHTLIGHT_SERIAL = 3,  // 夜灯
    SCENE_PARTY_SERIAL = 4,       // 聚会
    SCENE_LEISURE_SERIAL = 5,     // 休闲
    SCENE_SOFT_SERIAL = 6,        // 柔光
    SCENE_COLORFUL_SERIAL = 7     // 缤纷
} scene_type_serial_t;

/**
 * @brief 数据源
 */
typedef enum {
    DATA_SRC_LONG_CONN = 0,       // 长连接
    DATA_SRC_REMOTE = 1,          // 遥控器
    DATA_SRC_LAN = 2              // 局域网
} data_source_t;

/**
 * @brief 网络状态
 */
typedef enum {
    NET_STATE_SERVER_CONNECTED = 1,   // 服务器连接成功
    NET_STATE_SERVER_DISCONNECTED = 2, // 服务器断开
    NET_STATE_AP_CONNECTED = 3,       // AP连接成功
    NET_STATE_AP_DISCONNECTED = 4     // AP断开
} net_state_t;

/* ========== 数据结构定义 ========== */

/**
 * @brief 属性结构
 */
typedef struct {
    uint8_t attr_id;          // Attribute ID
    uint8_t param_len;        // 参数长度
    uint8_t param[32];        // 参数数据
} serial_attribute_t;

/**
 * @brief 串口帧结构
 */
typedef struct {
    uint16_t header;          // 帧头 0xAA55
    uint8_t length;           // 长度
    uint8_t opcode;           // 操作码
    uint8_t tseq;             // 交易序列号
    uint8_t attr_count;       // 属性数量
    serial_attribute_t attrs[SERIAL_MAX_ATTRIBUTES];  // 属性列表
    uint8_t checksum;         // 校验值
    uint8_t frame_data[SERIAL_MAX_FRAME_LEN];  // 完整帧数据
    uint8_t frame_len;        // 帧总长度
} serial_frame_t;

/**
 * @brief 设备状态结构（串口协议）
 */
typedef struct {
    // 开关状态
    uint8_t light_total_sw;   // 灯总开关 0:关 1:开 2:反转
    uint8_t white_light_sw;   // 白光灯开关
    uint8_t color_light_sw;   // 彩光灯开关
    uint8_t fan_sw;           // 风扇开关

    // 白光配置
    uint8_t white_br;         // 亮度 [1, 100]
    uint8_t white_ct;         // 色温 [0, 100]

    // 彩光配置
    uint8_t color_r;          // 红色 [0, 255]
    uint8_t color_g;          // 绿色 [0, 255]
    uint8_t color_b;          // 蓝色 [0, 255]
    uint8_t color_br;         // 亮度 [1, 100]

    // 渐变
    uint8_t fade_on;          // 开灯渐变（0.1S）
    uint8_t fade_off;         // 关灯渐变（0.1S）

    // 风扇
    uint8_t fan_speed;        // 风速档位
    uint8_t fan_mode;         // 风扇模式
    uint8_t fan_rock;         // 摇头 0:关 1:开
    uint8_t fan_dir;          // 转向 0:反 1:正 2:翻转

    // 情景
    uint8_t scene_type;       // 情景类型

    // 灯工作模式
    uint8_t light_mode;       // 灯光模式

    // 倒计时
    uint8_t light_countdown_en;    // 灯倒计时使能
    uint32_t light_countdown;      // 灯倒计时设置值（分钟, 0x9E, 规范[0,1440]）
    uint32_t light_countdown_left; // 灯倒计时剩余（秒, 0xA2, 规范[0,86400]）
    uint8_t fan_countdown_en;      // 风扇倒计时使能
    uint32_t fan_countdown;        // 风扇倒计时设置值（分钟, 0xA0, 规范[0,1440]）
    uint32_t fan_countdown_left;   // 风扇倒计时剩余（秒, 0xA3, 规范[0,86400]）

    // 模式
    uint8_t mute;             // 静音模式
    uint8_t anti_theft;       // 防盗模式
    uint8_t dnd;              // 勿扰模式
} serial_device_status_t;

/* ========== API函数声明 ========== */

/**
 * @brief 初始化串口帧
 * @param frame 帧结构指针
 */
void serial_init_frame(serial_frame_t *frame);

/**
 * @brief 计算校验和
 * @param data 数据指针
 * @param len 数据长度
 * @return 校验和
 */
uint8_t serial_calc_checksum(const uint8_t *data, uint8_t len);

/**
 * @brief 构建串口帧
 * @param frame 帧结构指针
 * @return 0:成功, -1:失败
 */
int serial_build_frame(serial_frame_t *frame);

/**
 * @brief 解析串口帧
 * @param data 接收到的数据
 * @param data_len 数据长度
 * @param frame 帧结构指针（输出）
 * @return 0:成功, -1:失败
 */
int serial_parse_frame(const uint8_t *data, uint8_t data_len, serial_frame_t *frame);

/**
 * @brief 添加属性到帧
 * @param frame 帧结构指针
 * @param attr_id Attribute ID
 * @param param 参数数据
 * @param param_len 参数长度
 * @return 0:成功, -1:失败
 */
int serial_add_attribute(serial_frame_t *frame, uint8_t attr_id, 
                         const uint8_t *param, uint8_t param_len);

/**
 * @brief 创建设置请求帧（WIFI->MCU）
 * @param frame 帧结构指针
 * @param tseq 序列号
 * @param attrs 属性列表
 * @param attr_count 属性数量
 * @return 0:成功, -1:失败
 */
int serial_create_set_req(serial_frame_t *frame, uint8_t tseq,
                          const serial_attribute_t *attrs, uint8_t attr_count);

/**
 * @brief 创建设置应答帧（MCU->WIFI）
 * @param frame 帧结构指针
 * @param tseq 序列号
 * @param error_code 错误码
 * @return 0:成功, -1:失败
 */
int serial_create_set_rsp(serial_frame_t *frame, uint8_t tseq, uint8_t error_code);

/**
 * @brief 创建上报请求帧（MCU->WIFI）
 * @param frame 帧结构指针
 * @param tseq 序列号
 * @param attrs 属性列表
 * @param attr_count 属性数量
 * @return 0:成功, -1:失败
 */
int serial_create_ind_req(serial_frame_t *frame, uint8_t tseq,
                          const serial_attribute_t *attrs, uint8_t attr_count);

/**
 * @brief 创建上报确认帧（WIFI->MCU）
 * @param frame 帧结构指针
 * @param tseq 序列号
 * @param error_code 错误码
 * @return 0:成功, -1:失败
 */
int serial_create_ind_cfm(serial_frame_t *frame, uint8_t tseq, uint8_t error_code);

/**
 * @brief 打印帧内容（调试用）
 * @param frame 帧结构指针
 */
void serial_print_frame(const serial_frame_t *frame);

/**
 * @brief 初始化设备状态
 * @param status 设备状态结构指针
 */
void serial_init_status(serial_device_status_t *status);

/**
 * @brief 解析属性到设备状态
 * @param attrs 属性列表
 * @param attr_count 属性数量
 * @param status 设备状态结构指针
 * @return 0:成功, -1:失败
 */
int serial_parse_attrs_to_status(const serial_attribute_t *attrs, uint8_t attr_count,
                                  serial_device_status_t *status);

/**
 * @brief 将设备状态转换为属性
 * @param status 设备状态结构指针
 * @param attrs 属性列表（输出）
 * @return 属性数量
 */
int serial_status_to_attrs(const serial_device_status_t *status, serial_attribute_t *attrs);

#ifdef __cplusplus
}
#endif

#endif /* COLINK_UART_PROTO_H */

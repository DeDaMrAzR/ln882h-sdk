/**
 * @file colink_net_proto.h
 * @brief 基于UIID 221酷宅风扇灯的网络通讯协议实现
 * 
 * 本文件定义了风扇灯设备的JSON协议数据结构和API接口
 * 支持功能：
 * - 设备能力上报
 * - 灯控制（总开关、白光、彩光、情景）
 * - 风扇控制（开关、风速、模式、转向、摇头）
 * - 定时器和倒计时
 * - 通电反应设置
 * 
 * @author CodeBuddy
 * @date 2026-07-02
 */

#ifndef COLINK_NET_PROTO_H
#define COLINK_NET_PROTO_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <stdio.h>
#include "cJSON.h"
#include "colink_uart_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========== 常量定义 ========== */
#define JSON_MAX_STRING_LEN      256
#define JSON_MAX_COLOR_COUNT     8
#define JSON_MAX_SCENE_TYPE      8

/* ========== 枚举定义 ========== */

typedef enum {
    COLINK_CMD_SRC_NET_UPD = 0, //数据源长链接
    COLINK_CMD_SRC_REM_CTL, //数据源遥控器
    COLINK_CMD_SRC_LAN, //数据源长局域网
    COLINK_CMD_SRC_BLE, //数据源ble
} colink_cmd_source_t;

/**
 * @brief 灯光模式枚举（能力位掩码）
 */
typedef enum {
    LIGHT_CAP_SCENE       = 1,  // 情景模式
    LIGHT_CAP_WHITE       = 2,  // 白光模式
    LIGHT_CAP_COLOR       = 4,  // 彩光模式
    LIGHT_CAP_WHITE_COLOR = 8   // 白光+彩光共存模式
} light_mode_t;

/**
 * @brief 灯光类型枚举（当前模式）
 */
typedef enum {
    L_TYPE_WHITE = 0,         // 白光
    L_TYPE_COLOR = 1,          // 彩光
    L_TYPE_SCENE = 2,          // 情景
    L_TYPE_WHITE_COLOR = 3     // 白光+彩光
} light_type_t;

/**
 * @brief 风扇模式枚举
 */
typedef enum {
    FAN_MODE_COMFORT = 0,  // 舒适模式
    FAN_MODE_NATURE = 1,   // 自然模式
    FAN_MODE_MANUAL = 2,   // 手动模式
    FAN_MODE_SLEEP = 3     // 睡眠模式
} fan_mode_t;

/**
 * @brief 风扇方向枚举
 */
typedef enum {
    FAN_DIR_REVERSE = 0,   // 反转
    FAN_DIR_FORWARD = 1    // 正转
} fan_direction_t;

/**
 * @brief 上电状态枚举
 */
typedef enum {
    STARTUP_OFF = 1,       // 上电关
    STARTUP_ON = 2,        // 上电开
    STARTUP_STAY = 4,      // 恢复断电前状态
    STARTUP_TOGGLE = 8,    // 反转（跟断电前状态相反）
    STARTUP_CUSTOM = 16     // 自定义
} startup_t;

/**
 * @brief 将 startup_t bitmask 枚举值转换为 0-4 的数组索引
 * @param s startup_t 值（单一值，非组合）
 * @return 0-4 的索引，未知值返回 0
 */
static inline uint8_t startup_to_index(startup_t s) {
    switch (s) {
        case STARTUP_OFF:    return 0;
        case STARTUP_ON:     return 1;
        case STARTUP_STAY:   return 2;
        case STARTUP_TOGGLE: return 3;
        case STARTUP_CUSTOM: return 4;
        default:             return 0;  // fallback
    }
}

/**
 * @brief 情景类型枚举
 */
typedef enum {
    SCENE_BRIGHT = 0,      // 明亮
    SCENE_GOODNIGHT = 1,   // 晚安
    SCENE_READ = 2,        // 阅读
    SCENE_NIGHTLIGHT = 3,  // 夜灯
    SCENE_PARTY = 4,       // 聚会
    SCENE_LEISURE = 5,     // 休闲
    SCENE_SOFT = 6,        // 柔光
    SCENE_COLORFUL = 7     // 缤纷
} scene_type_t;

/**
 * @brief 颜色变换模式枚举
 */
typedef enum {
    COLOR_TF_STATIC = 1,   // 静态
    COLOR_TF_GRADUAL = 2,  // 渐变
    COLOR_TF_JUMP = 3      // 跳变
} color_tf_t;

/**
 * @brief 网络指示灯状态枚举
 */
typedef enum {
    SLED_OFF = 0,        // 指示灯关
    SLED_ON = 1          // 指示灯开
} sled_status_t;



/**
 * @brief 网络指示灯状态枚举
 */
typedef enum {
    COLINK_FUNC_TYPE_MUTE           = (1ul << 0),        // 指示灯关
    COLINK_FUNC_TYPE_ANTITHEFT      = (1ul << 1),
    COLINK_FUNC_TYPE_DND            = (1ul << 2),
    COLINK_FUNC_TYPE_TSWITCH         = (1ul << 3),
} colink_func_type_t;


/* ========== 数据结构定义 ========== */

/**
 * @brief RGB颜色结构
 */
typedef struct {
    uint8_t r;  // 红色分量 [0, 255]
    uint8_t g;  // 绿色分量 [0, 255]
    uint8_t b;  // 蓝色分量 [0, 255]
} rgb_color_t;

/**
 * @brief 白光设置结构
 */
typedef struct {
    bool control;      // 是否支持控制
    bool bright;       // 是否支持亮度调节
    bool tem;          // 是否支持色温调节
    uint16_t tem_max;  // 色温最大值
    uint16_t tem_min;  // 色温最小值
} white_light_cap_t;

/**
 * @brief 彩光设置结构
 */
typedef struct {
    bool control;      // 是否支持控制
    bool bright;       // 是否支持亮度调节
    bool set_color;    // 是否支持颜色调节
} color_light_cap_t;

/**
 * @brief 灯光能力结构
 */
typedef struct {
    bool l_total_control;      //【能力】灯是否支持总开关（区别于 light.l_switch 当前状态）
    uint8_t model;             // 灯光模式（位掩码）
    uint8_t light_relations;   // 互斥关系（位掩码）
    uint16_t fade_max;         // 渐变最大值（秒）
    uint16_t fade_min;         // 渐变最小值（秒）
    bool timer;                // 支持定时器
    uint8_t start_up;          // 支持上电设置（位掩码）
    uint16_t countdown_max;    // 倒计时最大值（分钟）
    uint16_t countdown_min;    // 倒计时最小值（分钟）
    white_light_cap_t white_light;
    color_light_cap_t color_light;
} light_capabilities_t;

/**
 * @brief 风扇能力结构
 */
typedef struct {
    bool control;          // 是否支持控制
    uint8_t wind;          // 模式（位掩码）
    uint8_t speed_min;     // 风速最小值
    uint8_t speed_max;     // 风速最大值
    bool rock;             // 支持转向/摇头
    bool airflow;          // 支持风向
    uint16_t countdown_max;// 倒计时最大值（分钟）
    uint16_t countdown_min;// 倒计时最小值（分钟）
    bool timer;            // 支持定时器
    uint8_t start_up;      // 支持上电设置（位掩码）
} fan_capabilities_t;

/**
 * @brief 设备能力结构
 *
 * 注意：能力集合字段表达的是"设备【是否支持】某功能"(true/false)，
 * 与 device_status_t 中同名/同义字段(表达"当前【开关状态】")含义不同、
 * 命名相近但互不影响，切勿混淆。
 * 该结构由 MCU 通过串口能力集指令(0x95~0x99)上报设置。
 */
typedef struct {
    bool total_control;    //【能力】设备是否支持总开关
    light_capabilities_t light;
    fan_capabilities_t fan;
    bool mute;             //【能力】是否支持静音模式
    bool anti_theft;       //【能力】是否支持防盗模式
    bool dnd;              //【能力】是否支持勿扰模式
} device_capabilities_t;

/**
 * @brief 灯状态结构
 */
typedef struct {
    bool l_switch;         // 灯总开关
    light_type_t l_type;   // 灯光类型（枚举）
    bool lw_switch;        // 白光灯开关
    bool lc_switch;        // 彩光灯开关
    uint8_t white_br;      // 白光亮度 [0, 100]
    uint8_t white_ct;      // 白光色温 [0, 100]
    rgb_color_t color;     // 彩光颜色
    uint8_t color_br;      // 彩光亮度 [0, 100]
    scene_type_t scene_type; // 情景类型（枚举）
    uint8_t scene_br;      // 情景亮度 [1, 100]（动态情景用）
    uint8_t scene_tf;      // 颜色变换模式 [1, 3]
    uint8_t scene_sp;      // 颜色变化速度 [1, 100]
    uint8_t scene_color_num;   // 情景颜色数量
    rgb_color_t scene_colors[JSON_MAX_COLOR_COUNT]; // 情景颜色列表
    float fade_on;         // 开灯渐明时间（秒）
    float fade_off;        // 关灯渐暗时间（秒）
    bool l_countdown_enable;    // 灯倒计时使能
    uint32_t l_countdown_time;  // 倒计时时间戳
    uint16_t l_countdown_select; // 倒计时选择（分钟）
} light_status_t;

/**
 * @brief 风扇状态结构
 */
typedef struct {
    bool f_switch;         // 风扇开关
    fan_mode_t f_mode;     // 风扇模式
    uint8_t f_speed;       // 风速档位
    bool f_rock;           // 摇头
    fan_direction_t f_direction; // 风向
    bool f_countdown_enable;     // 风扇倒计时使能
    uint32_t f_countdown_time;   // 倒计时时间戳
    uint16_t f_countdown_select; // 倒计时选择（分钟）
} fan_status_t;

/**
 * @brief 风扇自定义上电配置结构
 */
typedef struct {
    bool f_switch;         // 风扇开关
    fan_mode_t f_mode;     // 风扇模式
    uint8_t f_speed;       // 风速档位
    bool f_rock;           // 摇头
    fan_direction_t f_direction; // 风向
} fan_startup_custom_t;

/**
 * @brief 灯自定义上电配置结构
 */
typedef struct {
    bool l_switch;         // 灯总开关
    light_type_t l_type;   // 灯光类型（枚举）
    bool lw_switch;        // 白光灯开关
    bool lc_switch;        // 彩光灯开关
    uint8_t white_br;      // 白光亮度 [0, 100]
    uint8_t white_ct;      // 白光色温 [0, 100]
    rgb_color_t color;      // 彩光颜色
    uint8_t color_br;      // 彩光亮度 [0, 100]
} light_startup_custom_t;

/**
 * @brief 设备状态结构
 *
 * 注意：其中 total_switch / mute / anti_theft / dnd 表示设备"当前【开关状态】"，
 * 与 device_capabilities_t 中同名/同义字段(表示"是否支持")含义不同，互不影响。
 */
typedef struct {
    bool total_switch;     //【状态】设备总开关当前状态
    light_status_t light;
    fan_status_t fan;
    bool mute;             //【状态】静音模式当前开关
    bool anti_theft;       //【状态】防盗模式当前开关
    bool dnd;              //【状态】勿扰模式当前开关
    startup_t f_startup;   // 风扇上电反应（枚举类型）
    startup_t l_startup;   // 灯上电反应（枚举类型）
    fan_startup_custom_t f_startup_custom;   // 风扇自定义上电配置
    light_startup_custom_t l_startup_custom; // 灯自定义上电配置
    sled_status_t sled_online;   // 网络指示灯（枚举类型）
} device_status_t;

/* ========== 全局变量（定义于 colink_net_proto.c） ========== */
extern device_capabilities_t g_dev_cap;   // 设备能力集
extern device_status_t g_device_sta;      // 设备当前状态

/* ========== API函数声明 ========== */

/**
 * @brief 初始化设备能力
 * @param caps 设备能力结构指针
 */
void json_init_capabilities(void);

/**
 * @brief 初始化设备状态
 * @param status 设备状态结构指针
 */
void json_init_status(device_status_t *status);

/**
 * @brief 解析JSON命令
 * @param json_str JSON字符串
 * @param status 设备状态结构指针（输出）
 * @return 0:成功, -1:失败
 */
int json_parse_command(const char *json_str, device_status_t *status);

/**
 * @brief 生成设备能力上报JSON
 * @param caps 设备能力结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_capabilities(const device_capabilities_t *caps, 
                                char **json_str);

/**
 * @brief 生成设备状态上报JSON
 * @param status 设备状态结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_status(const device_status_t *status, char **json_str);

/**
 * @brief 打印设备能力（调试用）
 * @param caps 设备能力结构指针
 */
void json_print_capabilities(const device_capabilities_t *caps);

/**
 * @brief 打印设备状态（调试用）
 * @param status 设备状态结构指针
 */
void json_print_status(const device_status_t *status);

/**
 * @brief 获取当前Unix时间戳
 * @return 当前Unix时间戳（秒）
 */
uint32_t json_get_current_timestamp(void);

/**
 * @brief 将Unix时间戳转换为可读字符串
 * @param timestamp Unix时间戳（秒）
 * @param time_str 输出字符串缓冲区
 * @param buf_size 缓冲区大小
 */
void json_timestamp_to_string(uint32_t timestamp, char *time_str, size_t buf_size);

/**
 * @brief 将可读时间字符串转换为Unix时间戳
 * @param time_str 时间字符串（格式："YYYY-MM-DD HH:MM:SS"）
 * @return Unix时间戳（秒），失败返回0
 */
uint32_t json_string_to_timestamp(const char *time_str);

/* ========== 变更追踪标志 ========== */

/**
 * @brief 设备状态变更标志（位掩码）
 * 
 * json_parse_command 解析后与旧状态对比，仅标记实际发生变化的字段，
 * 然后通过 build_changed_attrs 转换为串口属性，做到"只发送变化的部分"。
 */
typedef enum {
    COLINK_CHG_TOTAL_SW           = (1UL << 0),   // ATTR_TOTAL_SW
    COLINK_CHG_LIGHT_TOTAL_SW     = (1UL << 1),   // ATTR_LIGHT_TOTAL_SW
    COLINK_CHG_LIGHT_MODE         = (1UL << 2),   // ATTR_LIGHT_MODE
    COLINK_CHG_WHITE_LIGHT_SW     = (1UL << 3),   // ATTR_WHITE_LIGHT_SW
    COLINK_CHG_COLOR_LIGHT_SW     = (1UL << 4),   // ATTR_COLOR_LIGHT_SW
    COLINK_CHG_WHITE_LIGHT_CFG    = (1UL << 5),   // ATTR_WHITE_LIGHT_CFG (br+ct)
    COLINK_CHG_COLOR_LIGHT_CFG    = (1UL << 6),   // ATTR_COLOR_LIGHT_CFG (r,g,b+br)
    COLINK_CHG_FADE_ON            = (1UL << 7),   // ATTR_FADE_ON
    COLINK_CHG_FADE_OFF           = (1UL << 8),   // ATTR_FADE_OFF
    COLINK_CHG_SCENE_TYPE         = (1UL << 9),   // ATTR_SCENE_SWITCH
    COLINK_CHG_LIGHT_COUNTDOWN_EN = (1UL << 10),  // ATTR_LIGHT_COUNTDOWN_EN
    COLINK_CHG_LIGHT_COUNTDOWN    = (1UL << 11),  // ATTR_LIGHT_COUNTDOWN
    COLINK_CHG_FAN_SW             = (1UL << 12),  // ATTR_FAN_SW
    COLINK_CHG_FAN_MODE           = (1UL << 13),  // ATTR_FAN_MODE
    COLINK_CHG_FAN_SPEED          = (1UL << 14),  // ATTR_FAN_SPEED
    COLINK_CHG_FAN_ROCK           = (1UL << 15),  // ATTR_FAN_ROCK
    COLINK_CHG_FAN_DIR            = (1UL << 16),  // ATTR_FAN_DIR
    COLINK_CHG_FAN_COUNTDOWN_EN   = (1UL << 17),  // ATTR_FAN_COUNTDOWN_EN
    COLINK_CHG_FAN_COUNTDOWN      = (1UL << 18),  // ATTR_FAN_COUNTDOWN
    COLINK_CHG_FAN_STARTUP        = (1UL << 19),  // ATTR_FAN_STARTUP
    COLINK_CHG_LIGHT_STARTUP      = (1UL << 20),  // ATTR_LIGHT_STARTUP
    COLINK_CHG_MUTE               = (1UL << 21),  // ATTR_MUTE
    COLINK_CHG_ANTI_THEFT         = (1UL << 22),  // ATTR_ANTI_THEFT
    COLINK_CHG_DND                = (1UL << 23),  // ATTR_DND
    COLINK_CHG_SCENE_CONFIG       = (1UL << 24),  // ATTR_SCENE_CONFIG
} colink_change_flag_t;

/**
 * @brief 对比新旧设备状态，返回变更位掩码
 * @param old_sta 旧设备状态
 * @param new_sta 新设备状态
 * @return 变更标志位掩码，0 表示无变化
 */
uint32_t json_compare_status(const device_status_t *old_sta, const device_status_t *new_sta);

/**
 * @brief 将变更标志位掩码 + 新状态 转换为串口属性数组
 * @param changes 变更标志位掩码
 * @param status 新设备状态
 * @param attrs 串口属性数组（输出）
 * @param attr_count 输出属性数量
 * @return 0:成功, -1:无变化
 */
int json_build_changed_attrs(uint32_t changes, const device_status_t *status,
                              void *attrs, uint8_t *attr_count);

int colink_cmd_json_parse(char *data, uint8_t type);
int colink_net_json_packet(char *cmd, char **data);

/* ========== MCU→Cloud 反向同步 ========== */

/**
 * @brief 将串口属性数组同步到 JSON 层设备状态 (device_status_t)
 * 
 * 一一映射 serial_attribute_t[] 中的字段到 device_status_t 对应字段。
 * 枚举值天然对齐（JSON 层与串口层使用相同的枚举序号）。
 * 
 * @param attrs 串口属性数组
 * @param attr_count 属性数量
 * @param status 设备状态（JSON 层，输出）
 * @return 0:成功, -1:失败
 */
int serial_attrs_map_to_dev_status(const serial_attribute_t *attrs, uint8_t attr_count,
                                    device_status_t *status);

/**
 * @brief 将变更位掩码 + JSON 层状态 转换为最小 JSON 字符串
 * 
 * 仅生成 changes 中标记为"已变化"的字段，不包含未变更字段。
 * 
 * @param changes 变更位掩码
 * @param status 设备状态（JSON 层）
 * @param json_out 输出 JSON 字符串指针（调用方负责 cJSON_free）
 * @return 0:成功, -1:失败或无变化
 */
int json_generate_changed_status(uint32_t changes, const device_status_t *status,
                                  char **json_out);

/**
* @brief MCU→Cloud 功能设置命令入口
*
*
* @param attrs 串口属性数组
* @param attr_count 属性数量
*/
void colink_uart_attrs_to_cmd(const serial_attribute_t *attrs, uint8_t attr_count);

/**
 * @brief MCU→Cloud 上报入口：接收串口属性，同步状态，将变化部分上报云端
 * 
 * 完整流程：
 *  1. 快照旧 device_status_t
 *  2. serial_attrs_map_to_dev_status → 更新 g_device_sta
 *  3. json_compare_status → 变化位掩码
 *  4. json_generate_changed_status → 最小 JSON
 *  5. colinkSendUpdate → 上报云端
 * 
 * @param attrs 串口属性数组
 * @param attr_count 属性数量
 */
void colink_uart_attrs_to_cloud(const serial_attribute_t *attrs, uint8_t attr_count);

/**
 * @brief MCU→Cloud 能力集上报入口
 *
 * 解析 MCU 通过串口能力集指令(0x95~0x99)上报的能力，更新全局 g_dev_cap。
 * 当能力发生变化时，自动重新上报设备能力到云端，保证云端与 MCU 一致。
 * 仅处理能力集属性(0x95~0x99)，其余属性忽略。
 *
 * @param attrs 串口属性数组（一般直接传入 IND_REQ 帧的整组属性）
 * @param attr_count 属性数量
 */
void colink_uart_attrs_to_capabilities(const serial_attribute_t *attrs, uint8_t attr_count);

#ifdef __cplusplus
}
#endif

#endif /* COLINK_NET_PROTO_H */

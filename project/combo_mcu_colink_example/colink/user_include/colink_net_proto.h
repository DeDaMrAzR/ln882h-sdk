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

#ifdef __cplusplus
extern "C" {
#endif

/* ========== 常量定义 ========== */
#define JSON_MAX_STRING_LEN      256
#define JSON_MAX_COLOR_COUNT     8
#define JSON_MAX_SCENE_TYPE      8

/* ========== 枚举定义 ========== */

/**
 * @brief 灯光模式枚举（能力位掩码）
 */
typedef enum {
    LIGHT_MODE_SCENE = 1,      // 情景模式
    LIGHT_MODE_WHITE = 2,      // 白光模式
    LIGHT_MODE_COLOR = 4,      // 彩光模式
    LIGHT_MODE_WHITE_COLOR = 8 // 白光+彩光共存模式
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
    STARTUP_OFF = 0,       // 上电关
    STARTUP_ON = 1,        // 上电开
    STARTUP_STAY = 2,      // 恢复断电前状态
    STARTUP_TOGGLE = 3,    // 反转（跟断电前状态相反）
    STARTUP_CUSTOM = 4     // 自定义
} startup_t;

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
    bool l_total_control;      // 灯总开关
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
 */
typedef struct {
    bool total_control;    // 设备总开关
    light_capabilities_t light;
    fan_capabilities_t fan;
    bool mute;             // 静音模式
    bool anti_theft;       // 防盗模式
    bool dnd;              // 勿扰模式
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
 */
typedef struct {
    bool total_switch;     // 设备总开关
    light_status_t light;
    fan_status_t fan;
    bool mute;             // 静音模式
    bool anti_theft;       // 防盗模式
    bool dnd;              // 勿扰模式
    startup_t f_startup;   // 风扇上电反应（枚举类型）
    startup_t l_startup;   // 灯上电反应（枚举类型）
    fan_startup_custom_t f_startup_custom;   // 风扇自定义上电配置
    light_startup_custom_t l_startup_custom; // 灯自定义上电配置
    sled_status_t sled_online;   // 网络指示灯（枚举类型）
} device_status_t;

/**
 * @brief 动态情景配置结构
 */
typedef struct {
    scene_type_t scene_type;   // 情景类型
    uint8_t br;                // 亮度 [1, 100]
    uint8_t tf;                // 颜色变换模式 [1, 3]
    uint8_t sp;                // 颜色变化速度 [1, 100]
    uint8_t color_num;         // 颜色数量
    rgb_color_t colors[JSON_MAX_COLOR_COUNT]; // 颜色列表
} scene_config_t;

/* ========== API函数声明 ========== */

/**
 * @brief 初始化设备能力
 * @param caps 设备能力结构指针
 */
void json_init_capabilities(device_capabilities_t *caps);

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
                                char *json_str, size_t buf_size);

/**
 * @brief 生成设备状态上报JSON
 * @param status 设备状态结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_status(const device_status_t *status,
                          char *json_str, size_t buf_size);

/**
 * @brief 生成情景配置JSON
 * @param config 情景配置结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_scene_config(const scene_config_t *config,
                                char *json_str, size_t buf_size);

/**
 * @brief 解析情景配置JSON
 * @param json_str JSON字符串
 * @param config 情景配置结构指针（输出）
 * @return 0:成功, -1:失败
 */
int json_parse_scene_config(const char *json_str, scene_config_t *config);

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

int colink_cmd_json_parse(char *data, uint8_t type);
int colink_net_json_packet(char *cmd, char **data);

#ifdef __cplusplus
}
#endif

#endif /* COLINK_NET_PROTO_H */

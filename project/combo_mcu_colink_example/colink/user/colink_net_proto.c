/**
 * @file colink_net_proto.c
 * @brief 基于cJSON库的JSON网络通讯协议实现
 * 
 * 本文件使用cJSON库实现风扇灯设备的JSON协议解析和生成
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

#include "usr_ctrl.h"
#include "colink_net_proto.h"
#include "colink_lan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>


device_status_t g_dev_info;

/* ========== 时间转换函数 ========== */

/**
 * @brief 获取当前Unix时间戳
 * @return 当前Unix时间戳（秒）
 */
uint32_t json_get_current_timestamp(void) {
    return (uint32_t)time(NULL);
}

/**
 * @brief 将Unix时间戳转换为可读字符串
 * @param timestamp Unix时间戳（秒）
 * @param time_str 输出字符串缓冲区
 * @param buf_size 缓冲区大小
 */
void json_timestamp_to_string(uint32_t timestamp, char *time_str, size_t buf_size) {
    if (!time_str || buf_size == 0) return;
    
    struct tm *timeinfo;
    time_t t = (time_t)timestamp;
    timeinfo = localtime(&t);
    if (timeinfo) {
        strftime(time_str, buf_size, "%Y-%m-%d %H:%M:%S", timeinfo);
    } else {
        strncpy(time_str, "Invalid time", buf_size - 1);
        time_str[buf_size - 1] = '\0';
    }
}

/**
 * @brief 将可读时间字符串转换为Unix时间戳
 * @param time_str 时间字符串（格式："YYYY-MM-DD HH:MM:SS"）
 * @return Unix时间戳（秒），失败返回0
 */
uint32_t json_string_to_timestamp(const char *time_str) {
    if (!time_str) return 0;
    
    struct tm timeinfo;
    memset(&timeinfo, 0, sizeof(timeinfo));
    
    if (sscanf(time_str, "%d-%d-%d %d:%d:%d", 
                &timeinfo.tm_year, &timeinfo.tm_mon, &timeinfo.tm_mday,
                &timeinfo.tm_hour, &timeinfo.tm_min, &timeinfo.tm_sec) == 6) {
        timeinfo.tm_year -= 1900;  // tm_year从1900开始
        timeinfo.tm_mon -= 1;      // tm_mon从0开始
        return (uint32_t)mktime(&timeinfo);
    }
    
    return 0;
}

/* ========== 初始化函数 ========== */

/**
 * @brief 初始化设备能力为默认值
 * @param caps 设备能力结构指针
 */
void json_init_capabilities(void) {
    device_capabilities_t *caps = &g_dev_info;

    memset(caps, 0, sizeof(device_capabilities_t));
    
    /* 设备总控 */
    caps->total_control = true;
    caps->mute = true;
    caps->anti_theft = true;
    caps->dnd = true;
    
    /* 灯光能力 */
    caps->light.l_total_control = true;
    caps->light.model = LIGHT_MODE_WHITE; // 1|2|4=7
    caps->light.light_relations = LIGHT_MODE_WHITE;
    caps->light.fade_max = 10;
    caps->light.fade_min = 0;
    caps->light.timer = true;
    caps->light.start_up = (1 << STARTUP_ON); // 0b11111=31
    caps->light.countdown_max = 1440;
    caps->light.countdown_min = 0;
    
    /* 白光能力 */
    caps->light.white_light.control = true;
    caps->light.white_light.bright = true;
    caps->light.white_light.tem = true;
    caps->light.white_light.tem_max = 6500;
    caps->light.white_light.tem_min = 2700;
    
    /* 彩光能力 */
    caps->light.color_light.control = true;
    caps->light.color_light.bright = true;
    caps->light.color_light.set_color = true;
    
    /* 风扇能力 */
    caps->fan.control = true;
    caps->fan.wind = FAN_MODE_NATURE; // 0|1|2=7
    caps->fan.speed_min = 1;
    caps->fan.speed_max = 6;
    caps->fan.rock = true;
    caps->fan.airflow = true;
    caps->fan.countdown_max = 1440;
    caps->fan.countdown_min = 0;
    caps->fan.timer = true;
    caps->fan.start_up = STARTUP_OFF;
}

/**
 * @brief 初始化设备状态为默认值
 * @param status 设备状态结构指针
 */
void json_init_status(device_status_t *status) {
    if (!status) return;
    memset(status, 0, sizeof(device_status_t));
    
    /* 灯光默认状态 */
    status->light.l_switch = false;
    status->light.l_type = L_TYPE_WHITE;  // 默认白光模式
    status->light.lw_switch = false;
    status->light.lc_switch = false;
    status->light.white_br = 50;
    status->light.white_ct = 50;
    status->light.color.r = 255;
    status->light.color.g = 255;
    status->light.color.b = 255;
    status->light.color_br = 50;
    status->light.scene_type = SCENE_BRIGHT;  // 默认明亮情景
    status->light.fade_on = 0;
    status->light.fade_off = 0;
    status->light.l_countdown_enable = false;
    status->light.l_countdown_select = 0;
    
    /* 风扇默认状态 */
    status->fan.f_switch = false;
    status->fan.f_mode = FAN_MODE_COMFORT;
    status->fan.f_speed = 1;
    status->fan.f_rock = false;
    status->fan.f_direction = FAN_DIR_FORWARD;
    status->fan.f_countdown_enable = false;
    status->fan.f_countdown_select = 0;
    
    /* 其他默认状态 */
    status->total_switch = false;
    status->mute = false;
    status->anti_theft = false;
    status->dnd = false;
    status->f_startup = STARTUP_ON;   // 风扇上电默认开启
    status->l_startup = STARTUP_ON;   // 灯上电默认开启
    status->sled_online = SLED_ON;     // 网络指示灯默认开启
    
    /* 风扇自定义上电配置默认值 */
    status->f_startup_custom.f_switch = false;
    status->f_startup_custom.f_mode = FAN_MODE_COMFORT;
    status->f_startup_custom.f_speed = 1;
    status->f_startup_custom.f_rock = false;
    status->f_startup_custom.f_direction = FAN_DIR_FORWARD;
    
    /* 灯自定义上电配置默认值 */
    status->l_startup_custom.l_switch = false;
    status->l_startup_custom.l_type = L_TYPE_WHITE;  // 默认白光模式
    status->l_startup_custom.lw_switch = false;
    status->l_startup_custom.lc_switch = false;
    status->l_startup_custom.white_br = 50;
    status->l_startup_custom.white_ct = 50;
    status->l_startup_custom.color.r = 255;
    status->l_startup_custom.color.g = 255;
    status->l_startup_custom.color.b = 255;
    status->l_startup_custom.color_br = 50;
}

/* ========== JSON解析函数 ========== */

/**
 * @brief 解析JSON命令并更新设备状态
 * @param json_str JSON字符串
 * @param status 设备状态结构指针（输出）
 * @return 0:成功, -1:失败
 */
int json_parse_command(const char *json_str, device_status_t *status) {
    if (!json_str || !status) return -1;
    
    /* 解析JSON字符串 */
    cJSON *root = cJSON_Parse(json_str);
    if (!root) {
        Log_i("JSON parsing error: %s\n", cJSON_GetErrorPtr());
        return -1;
    }
    
    /* 解析总开关 */
    cJSON *item = cJSON_GetObjectItem(root, "totalSwitch");
    if (item && cJSON_IsBool(item)) {
        status->total_switch = cJSON_IsTrue(item);
    }
    
    /* 解析灯光相关 */
    item = cJSON_GetObjectItem(root, "lSwitch");
    if (item && cJSON_IsBool(item)) {
        status->light.l_switch = cJSON_IsTrue(item);
    }
    
    item = cJSON_GetObjectItem(root, "lType");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "white") == 0) {
            status->light.l_type = L_TYPE_WHITE;
        } else if (strcmp(item->valuestring, "color") == 0) {
            status->light.l_type = L_TYPE_COLOR;
        } else if (strcmp(item->valuestring, "scene") == 0) {
            status->light.l_type = L_TYPE_SCENE;
        } else if (strcmp(item->valuestring, "white_and_color") == 0) {
            status->light.l_type = L_TYPE_WHITE_COLOR;
        }
    }
    
    item = cJSON_GetObjectItem(root, "lwSwitch");
    if (item && cJSON_IsBool(item)) {
        status->light.lw_switch = cJSON_IsTrue(item);
    }
    
    item = cJSON_GetObjectItem(root, "lcSwitch");
    if (item && cJSON_IsBool(item)) {
        status->light.lc_switch = cJSON_IsTrue(item);
    }
    
    /* 解析白光参数 */
    item = cJSON_GetObjectItem(root, "whiteBr");
    if (item && cJSON_IsNumber(item)) {
        status->light.white_br = (uint8_t)item->valuedouble;
    }
    
    item = cJSON_GetObjectItem(root, "whiteCt");
    if (item && cJSON_IsNumber(item)) {
        status->light.white_ct = (uint8_t)item->valuedouble;
    }
    
    /* 解析彩光参数 */
    item = cJSON_GetObjectItem(root, "color");
    if (item && cJSON_IsObject(item)) {
        cJSON *r = cJSON_GetObjectItem(item, "r");
        cJSON *g = cJSON_GetObjectItem(item, "g");
        cJSON *b = cJSON_GetObjectItem(item, "b");
        if (r && cJSON_IsNumber(r)) status->light.color.r = (uint8_t)r->valuedouble;
        if (g && cJSON_IsNumber(g)) status->light.color.g = (uint8_t)g->valuedouble;
        if (b && cJSON_IsNumber(b)) status->light.color.b = (uint8_t)b->valuedouble;
    }
    
    item = cJSON_GetObjectItem(root, "colorBr");
    if (item && cJSON_IsNumber(item)) {
        status->light.color_br = (uint8_t)item->valuedouble;
    }
    
    /* 解析情景类型 */
    item = cJSON_GetObjectItem(root, "sceneType");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "bright") == 0) {
            status->light.scene_type = SCENE_BRIGHT;
        } else if (strcmp(item->valuestring, "goodNight") == 0) {
            status->light.scene_type = SCENE_GOODNIGHT;
        } else if (strcmp(item->valuestring, "read") == 0) {
            status->light.scene_type = SCENE_READ;
        } else if (strcmp(item->valuestring, "nightLight") == 0) {
            status->light.scene_type = SCENE_NIGHTLIGHT;
        } else if (strcmp(item->valuestring, "party") == 0) {
            status->light.scene_type = SCENE_PARTY;
        } else if (strcmp(item->valuestring, "leisure") == 0) {
            status->light.scene_type = SCENE_LEISURE;
        } else if (strcmp(item->valuestring, "soft") == 0) {
            status->light.scene_type = SCENE_SOFT;
        } else if (strcmp(item->valuestring, "colorful") == 0) {
            status->light.scene_type = SCENE_COLORFUL;
        }
    }
    
    /* 解析风扇相关 */
    item = cJSON_GetObjectItem(root, "fSwitch");
    if (item && cJSON_IsBool(item)) {
        status->fan.f_switch = cJSON_IsTrue(item);
    }
    
    item = cJSON_GetObjectItem(root, "fMode");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "comfort") == 0) {
            status->fan.f_mode = FAN_MODE_COMFORT;
        } else if (strcmp(item->valuestring, "nature") == 0) {
            status->fan.f_mode = FAN_MODE_NATURE;
        } else if (strcmp(item->valuestring, "manual") == 0) {
            status->fan.f_mode = FAN_MODE_MANUAL;
        } else if (strcmp(item->valuestring, "sleep") == 0) {
            status->fan.f_mode = FAN_MODE_SLEEP;
        }
    }
    
    item = cJSON_GetObjectItem(root, "fSpeed");
    if (item && cJSON_IsNumber(item)) {
        status->fan.f_speed = (uint8_t)item->valuedouble;
    }
    
    item = cJSON_GetObjectItem(root, "fRock");
    if (item && cJSON_IsBool(item)) {
        status->fan.f_rock = cJSON_IsTrue(item);
    }
    
    item = cJSON_GetObjectItem(root, "fDirection");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "forward") == 0) {
            status->fan.f_direction = FAN_DIR_FORWARD;
        } else if (strcmp(item->valuestring, "reverse") == 0) {
            status->fan.f_direction = FAN_DIR_REVERSE;
        }
    }
    
    /* 解析灯倒计时时间戳（uint32_t类型） */
    item = cJSON_GetObjectItem(root, "lCountdownTime");
    if (item && cJSON_IsNumber(item)) {
        status->light.l_countdown_time = (uint32_t)item->valuedouble;
    }
    
    /* 解析风扇倒计时时间戳（uint32_t类型） */
    item = cJSON_GetObjectItem(root, "fCountdownTime");
    if (item && cJSON_IsNumber(item)) {
        status->fan.f_countdown_time = (uint32_t)item->valuedouble;
    }
    
    /* 解析其他功能 */
    item = cJSON_GetObjectItem(root, "mute");
    if (item && cJSON_IsBool(item)) {
        status->mute = cJSON_IsTrue(item);
    }
    
    item = cJSON_GetObjectItem(root, "antiTheft");
    if (item && cJSON_IsBool(item)) {
        status->anti_theft = cJSON_IsTrue(item);
    }
    
    item = cJSON_GetObjectItem(root, "dnd");
    if (item && cJSON_IsBool(item)) {
        status->dnd = cJSON_IsTrue(item);
    }
    
    /* 解析网络指示灯状态 */
    item = cJSON_GetObjectItem(root, "sledOnline");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "off") == 0) {
            status->sled_online = SLED_OFF;
        } else if (strcmp(item->valuestring, "on") == 0) {
            status->sled_online = SLED_ON;
        }
    }
    
    /* 解析风扇上电反应 */
    item = cJSON_GetObjectItem(root, "fStartup");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "off") == 0) {
            status->f_startup = STARTUP_OFF;
        } else if (strcmp(item->valuestring, "on") == 0) {
            status->f_startup = STARTUP_ON;
        } else if (strcmp(item->valuestring, "stay") == 0) {
            status->f_startup = STARTUP_STAY;
        } else if (strcmp(item->valuestring, "toggle") == 0) {
            status->f_startup = STARTUP_TOGGLE;
        } else if (strcmp(item->valuestring, "custom") == 0) {
            status->f_startup = STARTUP_CUSTOM;
        }
    }
    
    /* 解析灯上电反应 */
    item = cJSON_GetObjectItem(root, "lStartup");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "off") == 0) {
            status->l_startup = STARTUP_OFF;
        } else if (strcmp(item->valuestring, "on") == 0) {
            status->l_startup = STARTUP_ON;
        } else if (strcmp(item->valuestring, "stay") == 0) {
            status->l_startup = STARTUP_STAY;
        } else if (strcmp(item->valuestring, "toggle") == 0) {
            status->l_startup = STARTUP_TOGGLE;
        } else if (strcmp(item->valuestring, "custom") == 0) {
            status->l_startup = STARTUP_CUSTOM;
        }
    }
    
    /* 解析风扇自定义上电配置 */
    cJSON *f_custom = cJSON_GetObjectItem(root, "fStartupCustom");
    if (f_custom && cJSON_IsObject(f_custom)) {
        cJSON *f_item = cJSON_GetObjectItem(f_custom, "fSwitch");
        if (f_item && cJSON_IsBool(f_item)) {
            status->f_startup_custom.f_switch = cJSON_IsTrue(f_item);
        }
        
        f_item = cJSON_GetObjectItem(f_custom, "fMode");
        if (f_item && cJSON_IsString(f_item)) {
            if (strcmp(f_item->valuestring, "comfort") == 0) {
                status->f_startup_custom.f_mode = FAN_MODE_COMFORT;
            } else if (strcmp(f_item->valuestring, "nature") == 0) {
                status->f_startup_custom.f_mode = FAN_MODE_NATURE;
            } else if (strcmp(f_item->valuestring, "manual") == 0) {
                status->f_startup_custom.f_mode = FAN_MODE_MANUAL;
            } else if (strcmp(f_item->valuestring, "sleep") == 0) {
                status->f_startup_custom.f_mode = FAN_MODE_SLEEP;
            }
        }
        
        f_item = cJSON_GetObjectItem(f_custom, "fSpeed");
        if (f_item && cJSON_IsNumber(f_item)) {
            status->f_startup_custom.f_speed = (uint8_t)f_item->valuedouble;
        }
        
        f_item = cJSON_GetObjectItem(f_custom, "fRock");
        if (f_item && cJSON_IsBool(f_item)) {
            status->f_startup_custom.f_rock = cJSON_IsTrue(f_item);
        }
        
        f_item = cJSON_GetObjectItem(f_custom, "fDirection");
        if (f_item && cJSON_IsString(f_item)) {
            if (strcmp(f_item->valuestring, "forward") == 0) {
                status->f_startup_custom.f_direction = FAN_DIR_FORWARD;
            } else if (strcmp(f_item->valuestring, "reverse") == 0) {
                status->f_startup_custom.f_direction = FAN_DIR_REVERSE;
            }
        }
    }
    
    /* 解析灯自定义上电配置 */
    cJSON *l_custom = cJSON_GetObjectItem(root, "lStartupCustom");
    if (l_custom && cJSON_IsObject(l_custom)) {
        cJSON *l_item = cJSON_GetObjectItem(l_custom, "lSwitch");
        if (l_item && cJSON_IsBool(l_item)) {
            status->l_startup_custom.l_switch = cJSON_IsTrue(l_item);
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "lType");
        if (l_item && cJSON_IsString(l_item)) {
            if (strcmp(l_item->valuestring, "white") == 0) {
                status->l_startup_custom.l_type = L_TYPE_WHITE;
            } else if (strcmp(l_item->valuestring, "color") == 0) {
                status->l_startup_custom.l_type = L_TYPE_COLOR;
            } else if (strcmp(l_item->valuestring, "scene") == 0) {
                status->l_startup_custom.l_type = L_TYPE_SCENE;
            } else if (strcmp(l_item->valuestring, "white_and_color") == 0) {
                status->l_startup_custom.l_type = L_TYPE_WHITE_COLOR;
            }
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "lwSwitch");
        if (l_item && cJSON_IsBool(l_item)) {
            status->l_startup_custom.lw_switch = cJSON_IsTrue(l_item);
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "lcSwitch");
        if (l_item && cJSON_IsBool(l_item)) {
            status->l_startup_custom.lc_switch = cJSON_IsTrue(l_item);
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "whiteBr");
        if (l_item && cJSON_IsNumber(l_item)) {
            status->l_startup_custom.white_br = (uint8_t)l_item->valuedouble;
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "whiteCt");
        if (l_item && cJSON_IsNumber(l_item)) {
            status->l_startup_custom.white_ct = (uint8_t)l_item->valuedouble;
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "color");
        if (l_item && cJSON_IsObject(l_item)) {
            cJSON *r = cJSON_GetObjectItem(l_item, "r");
            cJSON *g = cJSON_GetObjectItem(l_item, "g");
            cJSON *b = cJSON_GetObjectItem(l_item, "b");
            if (r && cJSON_IsNumber(r)) status->l_startup_custom.color.r = (uint8_t)r->valuedouble;
            if (g && cJSON_IsNumber(g)) status->l_startup_custom.color.g = (uint8_t)g->valuedouble;
            if (b && cJSON_IsNumber(b)) status->l_startup_custom.color.b = (uint8_t)b->valuedouble;
        }
        
        l_item = cJSON_GetObjectItem(l_custom, "colorBr");
        if (l_item && cJSON_IsNumber(l_item)) {
            status->l_startup_custom.color_br = (uint8_t)l_item->valuedouble;
        }
    }
    
    /* 清理JSON对象 */
    cJSON_Delete(root);
    
    return 0;
}

/* ========== JSON生成函数 ========== */

/**
 * @brief 生成设备能力上报JSON
 * @param caps 设备能力结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_capabilities(const device_capabilities_t *caps, 
                                char **json_str) {
    if (!caps) return -1;
    
    /* 创建根对象 */
    cJSON *root = cJSON_CreateObject();
    if (!root) return -1;
    
    /* 创建features对象 */
    cJSON *features = cJSON_CreateObject();
    if (!features) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(root, "features", features);
    
    /* 添加总控能力 */
    cJSON_AddBoolToObject(features, "totalControl", caps->total_control);
    
    /* 添加灯光能力 */
    cJSON *light = cJSON_CreateObject();
    if (!light) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(features, "light", light);
    
    cJSON_AddBoolToObject(light, "lTotalControl", caps->light.l_total_control);
    cJSON_AddNumberToObject(light, "model", caps->light.model);
    cJSON_AddNumberToObject(light, "lightRelations", caps->light.light_relations);
    cJSON_AddNumberToObject(light, "fadeMax", caps->light.fade_max);
    cJSON_AddNumberToObject(light, "fadeMin", caps->light.fade_min);
    cJSON_AddBoolToObject(light, "timer", caps->light.timer);
    cJSON_AddNumberToObject(light, "startUp", caps->light.start_up);
    cJSON_AddNumberToObject(light, "countdownMax", caps->light.countdown_max);
    cJSON_AddNumberToObject(light, "countdownMin", caps->light.countdown_min);
    
    /* 添加白光能力 */
    cJSON *white_light = cJSON_CreateObject();
    if (!white_light) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(light, "whiteLight", white_light);
    
    cJSON_AddBoolToObject(white_light, "control", caps->light.white_light.control);
    cJSON_AddBoolToObject(white_light, "bright", caps->light.white_light.bright);
    cJSON_AddBoolToObject(white_light, "tem", caps->light.white_light.tem);
    cJSON_AddNumberToObject(white_light, "temRangeMax", caps->light.white_light.tem_max);
    cJSON_AddNumberToObject(white_light, "temRangeMin", caps->light.white_light.tem_min);
    
    /* 添加彩光能力 */
    cJSON *color_light = cJSON_CreateObject();
    if (!color_light) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(light, "colorLight", color_light);
    
    cJSON_AddBoolToObject(color_light, "control", caps->light.color_light.control);
    cJSON_AddBoolToObject(color_light, "bright", caps->light.color_light.bright);
    cJSON_AddBoolToObject(color_light, "setColor", caps->light.color_light.set_color);
    
    /* 添加风扇能力 */
    cJSON *fan = cJSON_CreateObject();
    if (!fan) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(features, "fan", fan);
    
    cJSON_AddBoolToObject(fan, "control", caps->fan.control);
    cJSON_AddNumberToObject(fan, "wind", caps->fan.wind);
    cJSON_AddNumberToObject(fan, "speedMin", caps->fan.speed_min);
    cJSON_AddNumberToObject(fan, "speedMax", caps->fan.speed_max);
    cJSON_AddBoolToObject(fan, "rock", caps->fan.rock);
    cJSON_AddBoolToObject(fan, "airflow", caps->fan.airflow);
    cJSON_AddNumberToObject(fan, "countdownMax", caps->fan.countdown_max);
    cJSON_AddNumberToObject(fan, "countdownMin", caps->fan.countdown_min);
    cJSON_AddBoolToObject(fan, "timer", caps->fan.timer);
    cJSON_AddNumberToObject(fan, "startUp", caps->fan.start_up);
    
    /* 添加其他功能 */
    cJSON_AddBoolToObject(features, "mute", caps->mute);
    cJSON_AddBoolToObject(features, "antiTheft", caps->anti_theft);
    cJSON_AddBoolToObject(features, "dnd", caps->dnd);
    
    /* 生成JSON字符串 */
    char *json_out = cJSON_PrintUnformatted(root);
    if (!json_out) {
        cJSON_Delete(root);
        return -1;
    }
    
    /* 复制到输出缓冲区 */
    /*int result = 0;
    if (strlen(json_out) >= buf_size) {
        result = -1;
    } else {
        strncpy(json_str, json_out, buf_size - 1);
        json_str[buf_size - 1] = '\0';
    }*/
    *json_str = json_out;
    Log_i("cap %s:\n", json_out);

    /* 清理 */
    //cJSON_free(json_out);
    cJSON_Delete(root);

    return 0;
}

/**
 * @brief 生成设备状态上报JSON
 * @param status 设备状态结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_status(const device_status_t *status,
                          char *json_str, size_t buf_size) {
    if (!status || !json_str || buf_size == 0) return -1;
    
    /* 创建根对象 */
    cJSON *root = cJSON_CreateObject();
    if (!root) return -1;
    
    /* 添加总开关 */
    cJSON_AddBoolToObject(root, "totalSwitch", status->total_switch);
    
    /* 添加灯光状态 */
    cJSON_AddBoolToObject(root, "lSwitch", status->light.l_switch);
    
    /* 灯光类型枚举转字符串 */
    const char *ltype_str[] = {"white", "color", "scene", "white_and_color"};
    cJSON_AddStringToObject(root, "lType", ltype_str[status->light.l_type]);
    
    cJSON_AddBoolToObject(root, "lwSwitch", status->light.lw_switch);
    cJSON_AddBoolToObject(root, "lcSwitch", status->light.lc_switch);
    
    /* 添加白光状态 */
    cJSON_AddNumberToObject(root, "whiteBr", status->light.white_br);
    cJSON_AddNumberToObject(root, "whiteCt", status->light.white_ct);
    
    /* 添加彩光状态 */
    cJSON *color = cJSON_CreateObject();
    if (!color) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(root, "color", color);
    cJSON_AddNumberToObject(color, "r", status->light.color.r);
    cJSON_AddNumberToObject(color, "g", status->light.color.g);
    cJSON_AddNumberToObject(color, "b", status->light.color.b);
    
    cJSON_AddNumberToObject(root, "colorBr", status->light.color_br);
    
    /* 情景类型枚举转字符串 */
    const char *scene_str[] = {"bright", "goodNight", "read", "nightLight", 
                               "party", "leisure", "soft", "colorful"};
    cJSON_AddStringToObject(root, "sceneType", scene_str[status->light.scene_type]);
    
    /* 添加渐变时间 */
    cJSON_AddNumberToObject(root, "fadeOn", status->light.fade_on);
    cJSON_AddNumberToObject(root, "fadeOff", status->light.fade_off);
    
    /* 添加风扇状态 */
    cJSON_AddBoolToObject(root, "fSwitch", status->fan.f_switch);
    
    /* 风扇模式字符串 */
    const char *fmode_str[] = {"comfort", "nature", "manual", "sleep"};
    cJSON_AddStringToObject(root, "fMode", fmode_str[status->fan.f_mode]);
    
    cJSON_AddNumberToObject(root, "fSpeed", status->fan.f_speed);
    cJSON_AddBoolToObject(root, "fRock", status->fan.f_rock);
    
    /* 风扇方向字符串 */
    const char *fdir_str[] = {"reverse", "forward"};
    cJSON_AddStringToObject(root, "fDirection", fdir_str[status->fan.f_direction]);
    
    /* 添加灯倒计时时间戳（uint32_t类型，JSON数字格式） */
    cJSON_AddNumberToObject(root, "lCountdownTime", status->light.l_countdown_time);
    
    /* 添加风扇倒计时时间戳（uint32_t类型，JSON数字格式） */
    cJSON_AddNumberToObject(root, "fCountdownTime", status->fan.f_countdown_time);
    
    /* 添加其他功能 */
    cJSON_AddBoolToObject(root, "mute", status->mute);
    cJSON_AddBoolToObject(root, "antiTheft", status->anti_theft);
    cJSON_AddBoolToObject(root, "dnd", status->dnd);
    
    /* 添加上电反应（枚举转字符串） */
    const char *startup_str[] = {"off", "on", "stay", "toggle", "custom"};
    cJSON_AddStringToObject(root, "fStartup", startup_str[status->f_startup]);
    cJSON_AddStringToObject(root, "lStartup", startup_str[status->l_startup]);
    
    /* 网络指示灯状态（枚举转字符串） */
    const char *sled_str[] = {"off", "on"};
    cJSON_AddStringToObject(root, "sledOnline", sled_str[status->sled_online]);
    
    /* 添加风扇自定义上电配置 */
    if (status->f_startup == STARTUP_CUSTOM) {
        cJSON *f_custom = cJSON_CreateObject();
        if (f_custom) {
            cJSON_AddItemToObject(root, "fStartupCustom", f_custom);
            cJSON_AddBoolToObject(f_custom, "fSwitch", status->f_startup_custom.f_switch);
            
            const char *fmode_str[] = {"comfort", "nature", "manual", "sleep"};
            cJSON_AddStringToObject(f_custom, "fMode", fmode_str[status->f_startup_custom.f_mode]);
            
            cJSON_AddNumberToObject(f_custom, "fSpeed", status->f_startup_custom.f_speed);
            cJSON_AddBoolToObject(f_custom, "fRock", status->f_startup_custom.f_rock);
            
            const char *fdir_str[] = {"reverse", "forward"};
            cJSON_AddStringToObject(f_custom, "fDirection", fdir_str[status->f_startup_custom.f_direction]);
        }
    }
    
    /* 添加灯自定义上电配置 */
    if (status->l_startup == STARTUP_CUSTOM) {
        cJSON *l_custom = cJSON_CreateObject();
        if (l_custom) {
            cJSON_AddItemToObject(root, "lStartupCustom", l_custom);
            cJSON_AddBoolToObject(l_custom, "lSwitch", status->l_startup_custom.l_switch);
            
            /* 灯光类型枚举转字符串 */
            const char *ltype_str[] = {"white", "color", "scene", "white_and_color"};
            cJSON_AddStringToObject(l_custom, "lType", ltype_str[status->l_startup_custom.l_type]);
            
            cJSON_AddBoolToObject(l_custom, "lwSwitch", status->l_startup_custom.lw_switch);
            cJSON_AddBoolToObject(l_custom, "lcSwitch", status->l_startup_custom.lc_switch);
            cJSON_AddNumberToObject(l_custom, "whiteBr", status->l_startup_custom.white_br);
            cJSON_AddNumberToObject(l_custom, "whiteCt", status->l_startup_custom.white_ct);
            
            cJSON *color = cJSON_CreateObject();
            if (color) {
                cJSON_AddItemToObject(l_custom, "color", color);
                cJSON_AddNumberToObject(color, "r", status->l_startup_custom.color.r);
                cJSON_AddNumberToObject(color, "g", status->l_startup_custom.color.g);
                cJSON_AddNumberToObject(color, "b", status->l_startup_custom.color.b);
            }
            
            cJSON_AddNumberToObject(l_custom, "colorBr", status->l_startup_custom.color_br);
        }
    }
    
    /* 生成JSON字符串 */
    char *json_out = cJSON_PrintUnformatted(root);
    if (!json_out) {
        cJSON_Delete(root);
        return -1;
    }
    
    /* 复制到输出缓冲区 */
    int result = 0;
    if (strlen(json_out) >= buf_size) {
        result = -1;
    } else {
        strncpy(json_str, json_out, buf_size - 1);
        json_str[buf_size - 1] = '\0';
    }
    
    /* 清理 */
    cJSON_free(json_out);
    cJSON_Delete(root);
    
    return result;
}

/**
 * @brief 生成情景配置JSON
 * @param config 情景配置结构指针
 * @param json_str JSON字符串缓冲区
 * @param buf_size 缓冲区大小
 * @return 0:成功, -1:失败
 */
int json_generate_scene_config(const scene_config_t *config,
                                char *json_str, size_t buf_size) {
    if (!config || !json_str || buf_size == 0) return -1;
    
    /* 创建根对象 */
    cJSON *root = cJSON_CreateObject();
    if (!root) return -1;
    
    /* 添加情景类型 */
    const char *scene_str[] = {"bright", "goodNight", "read", "nightLight", 
                               "party", "leisure", "soft", "colorful"};
    cJSON_AddStringToObject(root, "sceneType", scene_str[config->scene_type]);
    
    /* 添加亮度和变换参数 */
    cJSON_AddNumberToObject(root, "br", config->br);
    cJSON_AddNumberToObject(root, "tf", config->tf);
    cJSON_AddNumberToObject(root, "sp", config->sp);
    cJSON_AddNumberToObject(root, "colorNum", config->color_num);
    
    /* 添加颜色数组 */
    cJSON *colors = cJSON_CreateArray();
    if (!colors) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddItemToObject(root, "colors", colors);
    
    for (int i = 0; i < config->color_num && i < JSON_MAX_COLOR_COUNT; i++) {
        cJSON *color = cJSON_CreateObject();
        if (!color) {
            cJSON_Delete(root);
            return -1;
        }
        cJSON_AddItemToArray(colors, color);
        cJSON_AddNumberToObject(color, "r", config->colors[i].r);
        cJSON_AddNumberToObject(color, "g", config->colors[i].g);
        cJSON_AddNumberToObject(color, "b", config->colors[i].b);
    }
    
    /* 生成JSON字符串 */
    char *json_out = cJSON_PrintUnformatted(root);
    if (!json_out) {
        cJSON_Delete(root);
        return -1;
    }
    
    /* 复制到输出缓冲区 */
    int result = 0;
    if (strlen(json_out) >= buf_size) {
        result = -1;
    } else {
        strncpy(json_str, json_out, buf_size - 1);
        json_str[buf_size - 1] = '\0';
    }
    
    /* 清理 */
    cJSON_free(json_out);
    cJSON_Delete(root);
    
    return result;
}

/**
 * @brief 解析情景配置JSON
 * @param json_str JSON字符串
 * @param config 情景配置结构指针（输出）
 * @return 0:成功, -1:失败
 */
int json_parse_scene_config(const char *json_str, scene_config_t *config) {
    if (!json_str || !config) return -1;
    
    /* 解析JSON字符串 */
    cJSON *root = cJSON_Parse(json_str);
    if (!root) return -1;
    
    /* 解析情景类型 */
    cJSON *item = cJSON_GetObjectItem(root, "sceneType");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "bright") == 0) {
            config->scene_type = SCENE_BRIGHT;
        } else if (strcmp(item->valuestring, "goodNight") == 0) {
            config->scene_type = SCENE_GOODNIGHT;
        } else if (strcmp(item->valuestring, "read") == 0) {
            config->scene_type = SCENE_READ;
        } else if (strcmp(item->valuestring, "nightLight") == 0) {
            config->scene_type = SCENE_NIGHTLIGHT;
        } else if (strcmp(item->valuestring, "party") == 0) {
            config->scene_type = SCENE_PARTY;
        } else if (strcmp(item->valuestring, "leisure") == 0) {
            config->scene_type = SCENE_LEISURE;
        } else if (strcmp(item->valuestring, "soft") == 0) {
            config->scene_type = SCENE_SOFT;
        } else if (strcmp(item->valuestring, "colorful") == 0) {
            config->scene_type = SCENE_COLORFUL;
        }
    }
    
    /* 解析亮度和变换参数 */
    item = cJSON_GetObjectItem(root, "br");
    if (item && cJSON_IsNumber(item)) {
        config->br = (uint8_t)item->valuedouble;
    }
    
    item = cJSON_GetObjectItem(root, "tf");
    if (item && cJSON_IsNumber(item)) {
        config->tf = (uint8_t)item->valuedouble;
    }
    
    item = cJSON_GetObjectItem(root, "sp");
    if (item && cJSON_IsNumber(item)) {
        config->sp = (uint8_t)item->valuedouble;
    }
    
    item = cJSON_GetObjectItem(root, "colorNum");
    if (item && cJSON_IsNumber(item)) {
        config->color_num = (uint8_t)item->valuedouble;
    }
    
    /* 解析颜色数组 */
    item = cJSON_GetObjectItem(root, "colors");
    if (item && cJSON_IsArray(item)) {
        int color_count = cJSON_GetArraySize(item);
        for (int i = 0; i < color_count && i < JSON_MAX_COLOR_COUNT; i++) {
            cJSON *color = cJSON_GetArrayItem(item, i);
            if (color && cJSON_IsObject(color)) {
                cJSON *r = cJSON_GetObjectItem(color, "r");
                cJSON *g = cJSON_GetObjectItem(color, "g");
                cJSON *b = cJSON_GetObjectItem(color, "b");
                if (r && cJSON_IsNumber(r)) config->colors[i].r = (uint8_t)r->valuedouble;
                if (g && cJSON_IsNumber(g)) config->colors[i].g = (uint8_t)g->valuedouble;
                if (b && cJSON_IsNumber(b)) config->colors[i].b = (uint8_t)b->valuedouble;
            }
        }
    }
    
    /* 清理JSON对象 */
    cJSON_Delete(root);
    
    return 0;
}

/* ========== 调试打印函数 ========== */

/**
 * @brief 打印设备能力（调试用）
 * @param caps 设备能力结构指针
 */
void json_print_capabilities(const device_capabilities_t *caps) {
    if (!caps) return;
    
    Log_i("=== Device Capabilities ===\n");
    Log_i("Total Control: %s\n", caps->total_control ? "true" : "false");
    Log_i("Light:\n");
    Log_i("  lTotalControl: %s\n", caps->light.l_total_control ? "true" : "false");
    Log_i("  model: %d (", caps->light.model);
    if (caps->light.model & LIGHT_MODE_SCENE) Log_i("SCENE ");
    if (caps->light.model & LIGHT_MODE_WHITE) Log_i("WHITE ");
    if (caps->light.model & LIGHT_MODE_COLOR) Log_i("COLOR ");
    Log_i(")\n");
    Log_i("  fade: [%d, %d] seconds\n", caps->light.fade_min, caps->light.fade_max);
    Log_i("  whiteLight: control=%s, bright=%s, tem=%s, temRange=[%d, %d]\n",
           caps->light.white_light.control ? "true" : "false",
           caps->light.white_light.bright ? "true" : "false",
           caps->light.white_light.tem ? "true" : "false",
           caps->light.white_light.tem_min, caps->light.white_light.tem_max);
    Log_i("Fan:\n");
    Log_i("  control: %s\n", caps->fan.control ? "true" : "false");
    Log_i("  speed: [%d, %d]\n", caps->fan.speed_min, caps->fan.speed_max);
    Log_i("  rock: %s, airflow: %s\n", 
           caps->fan.rock ? "true" : "false", caps->fan.airflow ? "true" : "false");
    Log_i("Other: mute=%s, antiTheft=%s, dnd=%s\n",
           caps->mute ? "true" : "false", 
           caps->anti_theft ? "true" : "false", 
           caps->dnd ? "true" : "false");
    Log_i("============================\n");
}

/**
 * @brief 打印设备状态（调试用）
 * @param status 设备状态结构指针
 */
void json_print_status(const device_status_t *status) {
    if (!status) return;
    
    Log_i("=== Device Status ===\n");
    Log_i("Total Switch: %s\n", status->total_switch ? "ON" : "OFF");
    Log_i("Light:\n");
    Log_i("  lSwitch: %s\n", status->light.l_switch ? "ON" : "OFF");
    
    /* 灯光类型枚举转字符串用于打印 */
    const char *ltype_print_str[] = {"white", "color", "scene", "white_and_color"};
    Log_i("  lType: %s\n", ltype_print_str[status->light.l_type]);
    
    Log_i("  lwSwitch: %s, lcSwitch: %s\n",
           status->light.lw_switch ? "ON" : "OFF",
           status->light.lc_switch ? "ON" : "OFF");
    Log_i("  white: br=%d, ct=%d\n", status->light.white_br, status->light.white_ct);
    Log_i("  color: R=%d, G=%d, B=%d, br=%d\n",
           status->light.color.r, status->light.color.g, 
           status->light.color.b, status->light.color_br);
    
    /* 情景类型枚举转字符串用于打印 */
    const char *scene_print_str[] = {"bright", "goodNight", "read", "nightLight", 
                                     "party", "leisure", "soft", "colorful"};
    Log_i("  sceneType: %s\n", scene_print_str[status->light.scene_type]);
    Log_i("Fan:\n");
    Log_i("  fSwitch: %s\n", status->fan.f_switch ? "ON" : "OFF");
    Log_i("  fMode: %d, fSpeed: %d\n", status->fan.f_mode, status->fan.f_speed);
    Log_i("  fRock: %s, fDirection: %d\n", 
           status->fan.f_rock ? "ON" : "OFF", status->fan.f_direction);
    Log_i("Other: mute=%s, antiTheft=%s, dnd=%s\n",
           status->mute ? "ON" : "OFF",
           status->anti_theft ? "ON" : "OFF",
           status->dnd ? "ON" : "OFF");
    
    /* 将上电反应枚举转换为字符串用于打印 */
    const char *startup_print_str[] = {"off", "on", "stay", "toggle", "custom"};
    Log_i("Startup: fStartup=%s, lStartup=%s\n", 
           startup_print_str[status->f_startup], 
           startup_print_str[status->l_startup]);
    
    /* 将网络指示灯状态枚举转换为字符串用于打印 */
    const char *sled_print_str[] = {"off", "on"};
    Log_i("SLED Online: %s\n", sled_print_str[status->sled_online]);
    
    /* 打印风扇自定义上电配置 */
    if (status->f_startup == STARTUP_CUSTOM) {
        const char *fmode_print_str[] = {"comfort", "nature", "manual", "sleep"};
        const char *fdir_print_str[] = {"reverse", "forward"};
        Log_i("Fan Custom Startup:\n");
        Log_i("  fSwitch: %s\n", status->f_startup_custom.f_switch ? "ON" : "OFF");
        Log_i("  fMode: %s, fSpeed: %d\n", 
               fmode_print_str[status->f_startup_custom.f_mode],
               status->f_startup_custom.f_speed);
        Log_i("  fRock: %s, fDirection: %s\n",
               status->f_startup_custom.f_rock ? "ON" : "OFF",
               fdir_print_str[status->f_startup_custom.f_direction]);
    }
    
    /* 打印灯自定义上电配置 */
    if (status->l_startup == STARTUP_CUSTOM) {
        Log_i("Light Custom Startup:\n");
        Log_i("  lSwitch: %s, lType: %s\n", 
               status->l_startup_custom.l_switch ? "ON" : "OFF",
               status->l_startup_custom.l_type);
        Log_i("  lwSwitch: %s, lcSwitch: %s\n",
               status->l_startup_custom.lw_switch ? "ON" : "OFF",
               status->l_startup_custom.lc_switch ? "ON" : "OFF");
        Log_i("  white: br=%d, ct=%d\n", 
               status->l_startup_custom.white_br, 
               status->l_startup_custom.white_ct);
        Log_i("  color: R=%d, G=%d, B=%d, br=%d\n",
               status->l_startup_custom.color.r,
               status->l_startup_custom.color.g,
               status->l_startup_custom.color.b,
               status->l_startup_custom.color_br);
    }
    
    Log_i("=======================\n");
}

device_status_t g_device_sta; 

int colink_cmd_json_parse(char *data, uint8_t type)
{
    cJSON *json_root = NULL;
    cJSON *item_obj = NULL;
    char * rsp = NULL;

    Log_i("[%s]", data);
    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    json_parse_command(data, &g_device_sta);


    cJSON_Delete(json_root);

    return 0;
}

int colink_lan_json_parse(char *data)
{
    cJSON *json_root = NULL;
    cJSON *iv = NULL;
    cJSON *data_payload = NULL;
    char *data_payload_decrypt = NULL;
    COLINK_LAN_DRIVER_ADAPTER* p_lan = get_colink_lan_handle();

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        LOG(LOG_LVL_INFO, "parse json failed\r\n");
        return -1;
    }

    data_payload = cJSON_GetObjectItem(json_root, "data");
    LN_COLINK_MALLOC(data_payload_decrypt, AES_CBC_DST_BUF_LENGTH, 0);
    if(p_lan->encrypt)
    {
        size_t olen = 0;

        uint8_t iv_val[16];
        mbedtls_base64_decode(iv_val, 16, &olen, (uint8_t *)iv->valuestring, strlen(iv->valuestring));
        p_lan->pXcrypt->decrypt((uint8_t *)data_payload->valuestring, iv_val, p_lan->pXcrypt->pKeyMd5, (uint8_t *)data_payload_decrypt);
    }
    else
    {
        strcpy(data_payload_decrypt, data_payload->valuestring);
    }
    LOG(LOG_LVL_INFO, "data_payload_decrypt: %s\r\n", data_payload_decrypt);

    if(data_payload_decrypt)
    {
        OS_Free(data_payload_decrypt);
    }

    cJSON_Delete(json_root);

    return 0;
}


int colink_cmd_json_packet(char *cmd, char **data)
{
    if(0 == strcmp(cmd, "capabilities")) {
        json_generate_capabilities(&g_dev_info, data);
    }

    return 0;
}



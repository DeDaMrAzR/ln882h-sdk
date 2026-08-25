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
#include "colink_uart_driver.h"
#include "colink_profile.h"
#include "colink_light_timer.h"
#include "colink_mcu_driver_port.h"
#include "colink_ble_driver_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>


device_capabilities_t g_dev_cap;
device_status_t g_device_sta; 

static int colink_plug_set_TZ(cJSON *obj);
static int colink_plug_set_timeZone(cJSON *obj);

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
 * @brief 初始化设备能力为默认值（兜底）
 *
 * 仅作为 MCU 尚未上报能力集时的兜底默认值；设备上线后，
 * MCU 应通过串口能力集指令(0x95~0x99)上报真实能力并覆盖此处。
 * @param caps 设备能力结构指针
 */
void json_init_capabilities(void) {
    device_capabilities_t *caps = &g_dev_cap;

    memset(caps, 0, sizeof(device_capabilities_t));

#if 1
    /* 设备总控 */
    caps->total_control = true;
    caps->mute = true;
    caps->anti_theft = true;
    caps->dnd = true;
    
    /* 灯光能力 */
    caps->light.l_total_control = true;
    caps->light.model = LIGHT_CAP_SCENE | LIGHT_CAP_WHITE | LIGHT_CAP_COLOR; // 1|2|4=7
    caps->light.light_relations = LIGHT_CAP_SCENE | LIGHT_CAP_WHITE | LIGHT_CAP_COLOR;
    caps->light.fade_max = 10;
    caps->light.fade_min = 0;
    caps->light.timer = true;
    caps->light.start_up = STARTUP_OFF | STARTUP_ON | STARTUP_STAY | STARTUP_TOGGLE | STARTUP_CUSTOM; // 0b11111=31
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
    caps->fan.start_up = STARTUP_OFF | STARTUP_ON | STARTUP_STAY | STARTUP_TOGGLE | STARTUP_CUSTOM; // 0b11111=31
#endif
}

/**
 * @brief 初始化设备状态为默认值
 * @param status 设备状态结构指针
 */
void json_init_status(device_status_t *status) {
    if (!status) return;
    memset(status, 0, sizeof(device_status_t));
#if 0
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
    status->light.scene_br = 50;
    status->light.scene_tf = 1;        // 默认静态
    status->light.scene_sp = 30;
    status->light.scene_color_num = 0; // 默认无色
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
#endif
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
    
    /* 解析情景类型 + 情景子对象数据 */
    {
        const char *scene_names[] = {"bright", "goodNight", "read", "nightLight", 
                                     "party", "leisure", "soft", "colorful"};
        scene_type_t scene_types[] = {SCENE_BRIGHT, SCENE_GOODNIGHT, SCENE_READ, SCENE_NIGHTLIGHT,
                                      SCENE_PARTY, SCENE_LEISURE, SCENE_SOFT, SCENE_COLORFUL};
        /* 静态情景（含白光ct），动态情景（含colorList） */
        bool scene_is_dynamic[] = {false, false, false, false, true, true, true, true};
        
        int scene_idx = -1;
        
        /* 通过 sceneType 字段确定情景类型 */
        item = cJSON_GetObjectItem(root, "sceneType");
        if (item && cJSON_IsString(item)) {
            for (int i = 0; i < 8; i++) {
                if (strcmp(item->valuestring, scene_names[i]) == 0) {
                    status->light.scene_type = scene_types[i];
                    scene_idx = i;
                    break;
                }
            }
        }
        
        /* 解析情景子对象数据（如 "bright": {"br":100, "ct":50} 或 "colorful": {"br":60, "tf":3, "sp":60, "colorList":[...]}） */
        if (scene_idx >= 0) {
            cJSON *scene_obj = cJSON_GetObjectItem(root, scene_names[scene_idx]);
            if (scene_obj && cJSON_IsObject(scene_obj)) {
                if (scene_is_dynamic[scene_idx]) {
                    /* 动态情景：解析 br/tf/sp/colorList */
                    cJSON *val = cJSON_GetObjectItem(scene_obj, "br");
                    if (val && cJSON_IsNumber(val)) status->light.scene_br = (uint8_t)val->valuedouble;
                    
                    val = cJSON_GetObjectItem(scene_obj, "tf");
                    if (val && cJSON_IsNumber(val)) status->light.scene_tf = (uint8_t)val->valuedouble;
                    
                    val = cJSON_GetObjectItem(scene_obj, "sp");
                    if (val && cJSON_IsNumber(val)) status->light.scene_sp = (uint8_t)val->valuedouble;
                    
                    /* 解析 colorList */
                    cJSON *color_list = cJSON_GetObjectItem(scene_obj, "colorList");
                    if (!color_list) color_list = cJSON_GetObjectItem(scene_obj, "colors");  // 兼容旧 key
                    if (color_list && cJSON_IsArray(color_list)) {
                        int count = cJSON_GetArraySize(color_list);
                        if (count > JSON_MAX_COLOR_COUNT) count = JSON_MAX_COLOR_COUNT;
                        status->light.scene_color_num = (uint8_t)count;
                        for (int j = 0; j < count; j++) {
                            cJSON *c = cJSON_GetArrayItem(color_list, j);
                            if (c && cJSON_IsObject(c)) {
                                cJSON *r = cJSON_GetObjectItem(c, "r");
                                cJSON *g = cJSON_GetObjectItem(c, "g");
                                cJSON *b = cJSON_GetObjectItem(c, "b");
                                if (r && cJSON_IsNumber(r)) status->light.scene_colors[j].r = (uint8_t)r->valuedouble;
                                if (g && cJSON_IsNumber(g)) status->light.scene_colors[j].g = (uint8_t)g->valuedouble;
                                if (b && cJSON_IsNumber(b)) status->light.scene_colors[j].b = (uint8_t)b->valuedouble;
                            }
                        }
                        /* 清空超出本次使用数量的残留颜色，避免旧数据干扰对比 */
                        for (int j = count; j < JSON_MAX_COLOR_COUNT; j++)
                            memset(&status->light.scene_colors[j], 0, sizeof(rgb_color_t));
                    }
                } else {
                    /* 静态情景：解析 br/ct → 映射为白光配置 */
                    cJSON *val = cJSON_GetObjectItem(scene_obj, "br");
                    if (val && cJSON_IsNumber(val)) status->light.white_br = (uint8_t)val->valuedouble;
                    
                    val = cJSON_GetObjectItem(scene_obj, "ct");
                    if (val && cJSON_IsNumber(val)) status->light.white_ct = (uint8_t)val->valuedouble;
                }
            }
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

    /* 解析灯倒计时时长选择（分钟） */
    item = cJSON_GetObjectItem(root, "lCountdownSelect");
    if (item && cJSON_IsNumber(item)) {
        status->light.l_countdown_select = (uint16_t)item->valuedouble;
    }

    /* 解析风扇倒计时时间戳（uint32_t类型） */
    item = cJSON_GetObjectItem(root, "fCountdownTime");
    if (item && cJSON_IsNumber(item)) {
        status->fan.f_countdown_time = (uint32_t)item->valuedouble;
    }

    /* 解析风扇倒计时时长选择（分钟） */
    item = cJSON_GetObjectItem(root, "fCountdownSelect");
    if (item && cJSON_IsNumber(item)) {
        status->fan.f_countdown_select = (uint16_t)item->valuedouble;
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
    *json_str = cJSON_PrintUnformatted(root);

    /* 清理 */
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
int json_generate_status(const device_status_t *status, char **json_str) {
    if (!status) return -1;
    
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
    
    /* 添加上电反应（枚举转字符串，需用 startup_to_index 转换 bitmask 值到索引） */
    const char *startup_str[] = {"off", "on", "stay", "toggle", "custom"};
    cJSON_AddStringToObject(root, "fStartup", startup_str[startup_to_index(status->f_startup)]);
    cJSON_AddStringToObject(root, "lStartup", startup_str[startup_to_index(status->l_startup)]);
    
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
    *json_str = cJSON_PrintUnformatted(root);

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
    if (caps->light.model & LIGHT_CAP_SCENE) Log_i("SCENE ");
    if (caps->light.model & LIGHT_CAP_WHITE) Log_i("WHITE ");
    if (caps->light.model & LIGHT_CAP_COLOR) Log_i("COLOR ");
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

    /* 将上电反应枚举转换为字符串用于打印（需用 startup_to_index 转换 bitmask 值到索引） */
    const char *startup_print_str[] = {"off", "on", "stay", "toggle", "custom"};
    Log_i("Startup: fStartup=%s, lStartup=%s\n", 
           startup_print_str[startup_to_index(status->f_startup)], 
           startup_print_str[startup_to_index(status->l_startup)]);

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

/* 本地辅助：32位转大端（避免跨文件依赖） */
static void uint32_to_big_endian(uint32_t val, uint8_t *bytes) {
    bytes[0] = (val >> 24) & 0xFF;
    bytes[1] = (val >> 16) & 0xFF;
    bytes[2] = (val >> 8) & 0xFF;
    bytes[3] = val & 0xFF;
}

/**
 * @brief 对比新旧设备状态，返回变更位掩码
 * 
 * 逐字段对比两个 device_status_t，标记发生变化的字段。
 * 嵌套结构也逐字段对比（color 使用 memcmp）。
 */
uint32_t json_compare_status(const device_status_t *old_sta, const device_status_t *new_sta)
{
    uint32_t changes = 0;

    if (!old_sta || !new_sta) return 0;

    /* 设备总开关 */
    if (old_sta->total_switch != new_sta->total_switch)
        changes |= COLINK_CHG_TOTAL_SW;

    /* 灯光 */
    if (old_sta->light.l_switch != new_sta->light.l_switch)
        changes |= COLINK_CHG_LIGHT_TOTAL_SW;
    switch(new_sta->light.l_type) {
        case L_TYPE_WHITE: 
            changes |= COLINK_CHG_WHITE_LIGHT_SW; break;
        case L_TYPE_COLOR: 
            changes |= COLINK_CHG_COLOR_LIGHT_SW; break;
        case L_TYPE_SCENE: 
        case L_TYPE_WHITE_COLOR: 
            changes |= COLINK_CHG_COLOR_LIGHT_SW | COLINK_CHG_WHITE_LIGHT_SW; break;
        default: break;
    }
    if (old_sta->light.l_type != new_sta->light.l_type)
        changes |= COLINK_CHG_LIGHT_MODE | COLINK_CHG_LIGHT_TOTAL_SW;
    if (old_sta->light.lw_switch != new_sta->light.lw_switch)
        changes |= COLINK_CHG_WHITE_LIGHT_SW | COLINK_CHG_LIGHT_TOTAL_SW;
    if (old_sta->light.lc_switch != new_sta->light.lc_switch)
        changes |= COLINK_CHG_COLOR_LIGHT_SW | COLINK_CHG_LIGHT_TOTAL_SW;
    if (old_sta->light.white_br != new_sta->light.white_br ||
        old_sta->light.white_ct != new_sta->light.white_ct)
        changes |= COLINK_CHG_WHITE_LIGHT_CFG | COLINK_CHG_LIGHT_TOTAL_SW;
    if (memcmp(&old_sta->light.color, &new_sta->light.color, sizeof(rgb_color_t)) != 0 ||
        old_sta->light.color_br != new_sta->light.color_br)
        changes |= COLINK_CHG_COLOR_LIGHT_CFG;
    if (old_sta->light.fade_on != new_sta->light.fade_on)
        changes |= COLINK_CHG_FADE_ON;
    if (old_sta->light.fade_off != new_sta->light.fade_off)
        changes |= COLINK_CHG_FADE_OFF;
    if (old_sta->light.scene_type != new_sta->light.scene_type)
        changes |= COLINK_CHG_SCENE_TYPE;
    if (old_sta->light.scene_br != new_sta->light.scene_br ||
        old_sta->light.scene_tf != new_sta->light.scene_tf ||
        old_sta->light.scene_sp != new_sta->light.scene_sp ||
        old_sta->light.scene_color_num != new_sta->light.scene_color_num) {
        changes |= COLINK_CHG_SCENE_CONFIG;
    } else {
        /* 仅比较实际使用的颜色数量，避免尾部残留数据造成误判 */
        uint8_t cmp_num = old_sta->light.scene_color_num;
        if (new_sta->light.scene_color_num < cmp_num)
            cmp_num = new_sta->light.scene_color_num;
        if (cmp_num > 0 &&
            memcmp(old_sta->light.scene_colors, new_sta->light.scene_colors,
                   sizeof(rgb_color_t) * cmp_num) != 0)
            changes |= COLINK_CHG_SCENE_CONFIG;
    }
    if (old_sta->light.l_countdown_enable != new_sta->light.l_countdown_enable)
        changes |= COLINK_CHG_LIGHT_COUNTDOWN_EN;
    if (old_sta->light.l_countdown_time != new_sta->light.l_countdown_time ||
        old_sta->light.l_countdown_select != new_sta->light.l_countdown_select)
        changes |= COLINK_CHG_LIGHT_COUNTDOWN;

    /* 风扇 */
    if (old_sta->fan.f_switch != new_sta->fan.f_switch)
        changes |= COLINK_CHG_FAN_SW;
    if (old_sta->fan.f_mode != new_sta->fan.f_mode)
        changes |= COLINK_CHG_FAN_SW | COLINK_CHG_FAN_MODE;
    if (old_sta->fan.f_speed != new_sta->fan.f_speed)
        changes |= COLINK_CHG_FAN_SW | COLINK_CHG_FAN_MODE | COLINK_CHG_FAN_SPEED;
    if (old_sta->fan.f_rock != new_sta->fan.f_rock)
        changes |= COLINK_CHG_FAN_SW | COLINK_CHG_FAN_ROCK;
    if (old_sta->fan.f_direction != new_sta->fan.f_direction)
        changes |= COLINK_CHG_FAN_SW | COLINK_CHG_FAN_DIR;
    if (old_sta->fan.f_countdown_enable != new_sta->fan.f_countdown_enable)
        changes |= COLINK_CHG_FAN_COUNTDOWN_EN;
    if (old_sta->fan.f_countdown_time != new_sta->fan.f_countdown_time ||
        old_sta->fan.f_countdown_select != new_sta->fan.f_countdown_select)
        changes |= COLINK_CHG_FAN_COUNTDOWN;

    /* 上电反应 */
    if (old_sta->f_startup != new_sta->f_startup ||
        (new_sta->f_startup == STARTUP_CUSTOM &&
         memcmp(&old_sta->f_startup_custom, &new_sta->f_startup_custom,
                sizeof(fan_startup_custom_t)) != 0))
        changes |= COLINK_CHG_FAN_STARTUP;

    if (old_sta->l_startup != new_sta->l_startup ||
        (new_sta->l_startup == STARTUP_CUSTOM &&
         memcmp(&old_sta->l_startup_custom, &new_sta->l_startup_custom,
                sizeof(light_startup_custom_t)) != 0))
        changes |= COLINK_CHG_LIGHT_STARTUP;

    /* 模式开关 */
    if (old_sta->mute != new_sta->mute)
        changes |= COLINK_CHG_MUTE;
    if (old_sta->anti_theft != new_sta->anti_theft)
        changes |= COLINK_CHG_ANTI_THEFT;
    if (old_sta->dnd != new_sta->dnd)
        changes |= COLINK_CHG_DND;

    return changes;
}

/**
 * @brief 将变更位掩码 + 新状态 转换为串口属性数组
 * 
 * 仅构建 changes 中标记为"已变化"的属性，减少串口帧体积。
 * JSON 层枚举值与串口层枚举值天然对齐，可直接强转。
 */
int json_build_changed_attrs(uint32_t changes, const device_status_t *status,
                              void *attrs_out, uint8_t *attr_count)
{
    serial_attribute_t *attrs = (serial_attribute_t *)attrs_out;
    uint8_t count = 0;

    if (!status || !attrs || !attr_count) return -1;
    if (changes == 0) { *attr_count = 0; return -1; }

    /* 设备总开关 */
    if (changes & COLINK_CHG_TOTAL_SW) {
        attrs[count].attr_id = ATTR_TOTAL_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->total_switch ? 1 : 0;
        count++;
    }
    /* 灯总开关 */
    if (changes & COLINK_CHG_LIGHT_TOTAL_SW) {
        attrs[count].attr_id = ATTR_LIGHT_TOTAL_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->light.l_switch ? 1 : 0;
        count++;
    }
    /* 灯工作模式 */
    if (changes & COLINK_CHG_LIGHT_MODE) {
        attrs[count].attr_id = ATTR_LIGHT_MODE;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)status->light.l_type;
        count++;
    }
    /* 白光开关 */
    if (changes & COLINK_CHG_WHITE_LIGHT_SW) {
        attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->light.lw_switch ? 1 : 0;
        count++;
    }
    /* 彩光开关 */
    if (changes & COLINK_CHG_COLOR_LIGHT_SW) {
        attrs[count].attr_id = ATTR_COLOR_LIGHT_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->light.lc_switch ? 1 : 0;
        count++;
    }
    /* 白光配置 (br + ct) */
    if (changes & COLINK_CHG_WHITE_LIGHT_CFG) {
        attrs[count].attr_id = ATTR_WHITE_LIGHT_CFG;
        attrs[count].param_len = 2;
        attrs[count].param[0] = status->light.white_br;
        attrs[count].param[1] = status->light.white_ct;
        count++;
    }
    /* 彩光配置 (R + G + B + Br) */
    if (changes & COLINK_CHG_COLOR_LIGHT_CFG) {
        attrs[count].attr_id = ATTR_COLOR_LIGHT_CFG;
        attrs[count].param_len = 4;
        attrs[count].param[0] = status->light.color.r;
        attrs[count].param[1] = status->light.color.g;
        attrs[count].param[2] = status->light.color.b;
        attrs[count].param[3] = status->light.color_br;
        count++;
    }
    /* 开灯渐变 (秒 → 0.1S 单位) */
    if (changes & COLINK_CHG_FADE_ON) {
        attrs[count].attr_id = ATTR_FADE_ON;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)(status->light.fade_on * 10);
        count++;
    }
    /* 关灯渐变 */
    if (changes & COLINK_CHG_FADE_OFF) {
        attrs[count].attr_id = ATTR_FADE_OFF;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)(status->light.fade_off * 10);
        count++;
    }
    /* 情景切换 */
    if (changes & COLINK_CHG_SCENE_TYPE) {
        attrs[count].attr_id = ATTR_SCENE_SWITCH;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)status->light.scene_type;
        count++;
    }
    /* 动态情景配置 (scene_type + br + tf + sp + color_num + colors) */
    if (changes & COLINK_CHG_SCENE_CONFIG) {
        attrs[count].attr_id = ATTR_SCENE_CONFIG;
        uint8_t idx = 0;
        attrs[count].param[idx++] = (uint8_t)status->light.scene_type;
        attrs[count].param[idx++] = status->light.scene_br;
        attrs[count].param[idx++] = status->light.scene_tf;
        attrs[count].param[idx++] = status->light.scene_sp;
        attrs[count].param[idx++] = status->light.scene_color_num;
        for (uint8_t j = 0; j < status->light.scene_color_num && j < JSON_MAX_COLOR_COUNT; j++) {
            attrs[count].param[idx++] = status->light.scene_colors[j].r;
            attrs[count].param[idx++] = status->light.scene_colors[j].g;
            attrs[count].param[idx++] = status->light.scene_colors[j].b;
        }
        attrs[count].param_len = idx;
        count++;
    }
    /* 灯倒计时使能 */
    if (changes & COLINK_CHG_LIGHT_COUNTDOWN_EN) {
        attrs[count].attr_id = ATTR_LIGHT_COUNTDOWN_EN;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->light.l_countdown_enable ? 1 : 0;
        count++;
    }
    /* 灯倒计时（uint32 大端，单位: 分钟，串口协议0x9E） */
    if (changes & COLINK_CHG_LIGHT_COUNTDOWN) {
        attrs[count].attr_id = ATTR_LIGHT_COUNTDOWN;
        attrs[count].param_len = 4;
        uint32_to_big_endian(status->light.l_countdown_select, attrs[count].param);
        count++;
    }
    /* 风扇开关 */
    if (changes & COLINK_CHG_FAN_SW) {
        attrs[count].attr_id = ATTR_FAN_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->fan.f_switch ? 1 : 0;
        count++;
    }
    /* 风扇模式 */
    if (changes & COLINK_CHG_FAN_MODE) {
        attrs[count].attr_id = ATTR_FAN_MODE;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)status->fan.f_mode;
        count++;
    }
    /* 风扇风速 */
    if (changes & COLINK_CHG_FAN_SPEED) {
        attrs[count].attr_id = ATTR_FAN_SPEED;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->fan.f_speed;
        count++;
    }
    /* 风扇摇头 */
    if (changes & COLINK_CHG_FAN_ROCK) {
        attrs[count].attr_id = ATTR_FAN_ROCK;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->fan.f_rock ? 1 : 0;
        count++;
    }
    /* 风扇转向 */
    if (changes & COLINK_CHG_FAN_DIR) {
        attrs[count].attr_id = ATTR_FAN_DIR;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)status->fan.f_direction;
        count++;
    }
    /* 风扇倒计时使能 */
    if (changes & COLINK_CHG_FAN_COUNTDOWN_EN) {
        attrs[count].attr_id = ATTR_FAN_COUNTDOWN_EN;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->fan.f_countdown_enable ? 1 : 0;
        count++;
    }
    /* 风扇倒计时（uint32 大端，单位: 分钟，串口协议0xA0） */
    if (changes & COLINK_CHG_FAN_COUNTDOWN) {
        attrs[count].attr_id = ATTR_FAN_COUNTDOWN;
        attrs[count].param_len = 4;
        uint32_to_big_endian(status->fan.f_countdown_select, attrs[count].param);
        count++;
    }
    /* 风扇上电反应 + 自定义配置 */
    if (changes & COLINK_CHG_FAN_STARTUP) {
        attrs[count].attr_id = ATTR_FAN_STARTUP;
        if (status->f_startup == STARTUP_CUSTOM) {
            attrs[count].param_len = 4;
            attrs[count].param[0] = (uint8_t)status->f_startup;
            attrs[count].param[1] = (uint8_t)status->f_startup_custom.f_switch;
            attrs[count].param[2] = (uint8_t)status->f_startup_custom.f_mode;
            attrs[count].param[3] = status->f_startup_custom.f_speed;
        } else {
            attrs[count].param_len = 1;
            attrs[count].param[0] = (uint8_t)status->f_startup;
        }
        count++;
    }
    /* 灯上电反应 + 自定义配置 */
    if (changes & COLINK_CHG_LIGHT_STARTUP) {
        attrs[count].attr_id = ATTR_LIGHT_STARTUP;
        if (status->l_startup == STARTUP_CUSTOM) {
            attrs[count].param_len = 6;
            attrs[count].param[0] = (uint8_t)status->l_startup;
            attrs[count].param[1] = (uint8_t)status->l_startup_custom.l_switch;
            attrs[count].param[2] = (uint8_t)status->l_startup_custom.l_type;
            attrs[count].param[3] = status->l_startup_custom.white_br;
            attrs[count].param[4] = status->l_startup_custom.white_ct;
            attrs[count].param[5] = status->l_startup_custom.color_br;
        } else {
            attrs[count].param_len = 1;
            attrs[count].param[0] = (uint8_t)status->l_startup;
        }
        count++;
    }
    /* 静音模式 */
    if (changes & COLINK_CHG_MUTE) {
        attrs[count].attr_id = ATTR_MUTE;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->mute ? 1 : 0;
        count++;
    }
    /* 防盗模式 */
    if (changes & COLINK_CHG_ANTI_THEFT) {
        attrs[count].attr_id = ATTR_ANTI_THEFT;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->anti_theft ? 1 : 0;
        count++;
    }
    /* 勿扰模式 */
    if (changes & COLINK_CHG_DND) {
        attrs[count].attr_id = ATTR_DND;
        attrs[count].param_len = 1;
        attrs[count].param[0] = status->dnd ? 1 : 0;
        count++;
    }

    *attr_count = count;
    return (count > 0) ? 0 : -1;
}

int colink_cmd_json_parse(char *data, uint8_t type)
{
    cJSON *json_root = NULL;
    cJSON *item_obj = NULL;
    char * rsp = NULL;

#ifdef DEBUG_PROTO_RAW_DATA
    for(int kk=0;kk<strlen(data);kk++) {
        LOG(LOG_LVL_INFO, "%c", data[kk]);
    }
    LOG(LOG_LVL_INFO, "\r\n");
#endif

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    /*
     * Step 1: 快照旧状态
     */
    device_status_t old_status = g_device_sta;

    /*
     * Step 2: 解析 JSON 并更新 g_device_sta
     */
    json_parse_command(data, &g_device_sta);

    /*
     * Step 3: 对比新旧状态，仅提取发生变化的部分
     */
    uint32_t changes = json_compare_status(&old_status, &g_device_sta);

    if (changes == 0) {
        Log_i("no changes detected, skip uart send\n");
    } else {
        /*
         * Step 4: 将变化字段转为串口属性，通过 UART 下发到 MCU
         */
        serial_attribute_t attrs[SERIAL_MAX_ATTRIBUTES];
        uint8_t attr_count = 0;

        if (json_build_changed_attrs(changes, &g_device_sta, attrs, &attr_count) == 0) {
            Log_i("sending %d changed attrs via UART\n", attr_count);
            colink_uart_send_set_attrs(attrs, attr_count, type);
        }
    }

    /* 定时器设置独立于普通状态命令：即使本次状态无变化也要解析并保存到本地 */
    cJSON *timers_item = cJSON_GetObjectItem(json_root, "timers");
    if (timers_item) {
        colink_light_set_timers(json_root);
    }

    cJSON *timeZone = cJSON_GetObjectItem(json_root, "timeZone");
    if (timeZone) {
        colink_plug_set_timeZone(json_root);
    }
    cJSON *TZ = cJSON_GetObjectItem(json_root, "TZ");
    if (TZ) {
        colink_plug_set_TZ(json_root);
    }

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
        json_generate_capabilities(&g_dev_cap, data);
    } else if(0 == strcmp(cmd, "status")) {
        json_generate_status(&g_device_sta, data);
    }
#ifdef DEBUG_PROTO_RAW_DATA
    for(int kk=0;kk<strlen(data);kk++) {
        LOG(LOG_LVL_INFO, "%c", data[kk]);
    }
    LOG(LOG_LVL_INFO, "\r\n");
#endif

    return 0;
}

/* ========== 定时器动作解析 / 生效 ========== */

/**
 * @brief 解析定时器 "do" 负载，填充动作状态与字段掩码
 *
 * 复用 json_parse_command 同款的字段名映射（fSwitch/fMode/fSpeed/lSwitch/lType/
 * whiteBr/whiteCt/color/sceneType ...），但额外用 present 掩码记录 JSON 中真实
 * 出现的字段，确保定时器生效时只套用被指定的字段，不会把未指定的状态覆盖成默认值。
 */
void colink_json_parse_timer_action(cJSON *do_obj, colink_light_timer *timer)
{
    if (!timer) return;

    timer->present = 0;
    if (!do_obj || !cJSON_IsObject(do_obj)) {
        return;
    }

    /* 风扇字段 */
    cJSON *item = NULL;

    item = cJSON_GetObjectItem(do_obj, "fSwitch");
    if (item && cJSON_IsBool(item)) {
        timer->sta.fan.f_switch = cJSON_IsTrue(item);
        timer->present |= COLINK_TIMER_F_SWITCH;
    }

    item = cJSON_GetObjectItem(do_obj, "fMode");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "comfort") == 0) {
            timer->sta.fan.f_mode = FAN_MODE_COMFORT;
        } else if (strcmp(item->valuestring, "nature") == 0) {
            timer->sta.fan.f_mode = FAN_MODE_NATURE;
        } else if (strcmp(item->valuestring, "manual") == 0) {
            timer->sta.fan.f_mode = FAN_MODE_MANUAL;
        } else if (strcmp(item->valuestring, "sleep") == 0) {
            timer->sta.fan.f_mode = FAN_MODE_SLEEP;
        }
        timer->present |= COLINK_TIMER_F_MODE;
    }

    item = cJSON_GetObjectItem(do_obj, "fSpeed");
    if (item && cJSON_IsNumber(item)) {
        timer->sta.fan.f_speed = (uint8_t)item->valuedouble;
        timer->present |= COLINK_TIMER_F_SPEED;
    }

    item = cJSON_GetObjectItem(do_obj, "fRock");
    if (item && cJSON_IsBool(item)) {
        timer->sta.fan.f_rock = cJSON_IsTrue(item);
        timer->present |= COLINK_TIMER_F_ROCK;
    }

    item = cJSON_GetObjectItem(do_obj, "fDirection");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "forward") == 0) {
            timer->sta.fan.f_direction = FAN_DIR_FORWARD;
        } else if (strcmp(item->valuestring, "reverse") == 0) {
            timer->sta.fan.f_direction = FAN_DIR_REVERSE;
        }
        timer->present |= COLINK_TIMER_F_DIR;
    }

    /* 灯光总开关 / 类型 / 子灯开关 */
    item = cJSON_GetObjectItem(do_obj, "lSwitch");
    if (item && cJSON_IsBool(item)) {
        timer->sta.light.l_switch = cJSON_IsTrue(item);
        timer->present |= COLINK_TIMER_L_SWITCH;
    }

    item = cJSON_GetObjectItem(do_obj, "lType");
    if (item && cJSON_IsString(item)) {
        if (strcmp(item->valuestring, "white") == 0) {
            timer->sta.light.l_type = L_TYPE_WHITE;
        } else if (strcmp(item->valuestring, "color") == 0) {
            timer->sta.light.l_type = L_TYPE_COLOR;
        } else if (strcmp(item->valuestring, "scene") == 0) {
            timer->sta.light.l_type = L_TYPE_SCENE;
        } else if (strcmp(item->valuestring, "white_and_color") == 0) {
            timer->sta.light.l_type = L_TYPE_WHITE_COLOR;
        }
        timer->present |= COLINK_TIMER_L_TYPE;
    }

    item = cJSON_GetObjectItem(do_obj, "lwSwitch");
    if (item && cJSON_IsBool(item)) {
        timer->sta.light.lw_switch = cJSON_IsTrue(item);
        timer->present |= COLINK_TIMER_LW_SWITCH;
    }

    item = cJSON_GetObjectItem(do_obj, "lcSwitch");
    if (item && cJSON_IsBool(item)) {
        timer->sta.light.lc_switch = cJSON_IsTrue(item);
        timer->present |= COLINK_TIMER_LC_SWITCH;
    }

    /* 白光亮度 / 色温 */
    item = cJSON_GetObjectItem(do_obj, "whiteBr");
    if (item && cJSON_IsNumber(item)) {
        timer->sta.light.white_br = (uint8_t)item->valuedouble;
        timer->present |= COLINK_TIMER_WHITE_BR;
    }

    item = cJSON_GetObjectItem(do_obj, "whiteCt");
    if (item && cJSON_IsNumber(item)) {
        timer->sta.light.white_ct = (uint8_t)item->valuedouble;
        timer->present |= COLINK_TIMER_WHITE_CT;
    }

    /* 彩光颜色 / 亮度 */
    item = cJSON_GetObjectItem(do_obj, "color");
    if (item && cJSON_IsObject(item)) {
        cJSON *r = cJSON_GetObjectItem(item, "r");
        cJSON *g = cJSON_GetObjectItem(item, "g");
        cJSON *b = cJSON_GetObjectItem(item, "b");
        if (r && cJSON_IsNumber(r)) timer->sta.light.color.r = (uint8_t)r->valuedouble;
        if (g && cJSON_IsNumber(g)) timer->sta.light.color.g = (uint8_t)g->valuedouble;
        if (b && cJSON_IsNumber(b)) timer->sta.light.color.b = (uint8_t)b->valuedouble;
        timer->present |= COLINK_TIMER_COLOR;
    }

    item = cJSON_GetObjectItem(do_obj, "colorBr");
    if (item && cJSON_IsNumber(item)) {
        timer->sta.light.color_br = (uint8_t)item->valuedouble;
        timer->present |= COLINK_TIMER_COLOR_BR;
    }

    /* 情景类型 + 情景子对象（br/tf/sp） */
    item = cJSON_GetObjectItem(do_obj, "sceneType");
    if (item && cJSON_IsString(item)) {
        const char *scene_names[] = {"bright", "goodNight", "read", "nightLight",
                                     "party", "leisure", "soft", "colorful"};
        scene_type_t scene_types[] = {SCENE_BRIGHT, SCENE_GOODNIGHT, SCENE_READ, SCENE_NIGHTLIGHT,
                                      SCENE_PARTY, SCENE_LEISURE, SCENE_SOFT, SCENE_COLORFUL};
        for (int i = 0; i < 8; i++) {
            if (strcmp(item->valuestring, scene_names[i]) == 0) {
                timer->sta.light.scene_type = scene_types[i];
                break;
            }
        }
        timer->present |= COLINK_TIMER_SCENE_TYPE;

        /* 情景子对象（如 "bright": {"br":..,"ct":..} 或 "colorful": {"br":..,"tf":..,"sp":..}） */
        cJSON *scene_obj = cJSON_GetObjectItem(do_obj, item->valuestring);
        if (scene_obj && cJSON_IsObject(scene_obj)) {
            cJSON *val = cJSON_GetObjectItem(scene_obj, "br");
            if (val && cJSON_IsNumber(val)) {
                timer->sta.light.scene_br = (uint8_t)val->valuedouble;
                timer->present |= COLINK_TIMER_SCENE_BR;
            }
            val = cJSON_GetObjectItem(scene_obj, "tf");
            if (val && cJSON_IsNumber(val)) {
                timer->sta.light.scene_tf = (uint8_t)val->valuedouble;
                timer->present |= COLINK_TIMER_SCENE_TF;
            }
            val = cJSON_GetObjectItem(scene_obj, "sp");
            if (val && cJSON_IsNumber(val)) {
                timer->sta.light.scene_sp = (uint8_t)val->valuedouble;
                timer->present |= COLINK_TIMER_SCENE_SP;
            }
        }
    }

    /* 渐明 / 渐暗时间 */
    item = cJSON_GetObjectItem(do_obj, "fadeOn");
    if (item && cJSON_IsNumber(item)) {
        timer->sta.light.fade_on = (float)item->valuedouble;
        timer->present |= COLINK_TIMER_FADE_ON;
    }
    item = cJSON_GetObjectItem(do_obj, "fadeOff");
    if (item && cJSON_IsNumber(item)) {
        timer->sta.light.fade_off = (float)item->valuedouble;
        timer->present |= COLINK_TIMER_FADE_OFF;
    }
}

/**
 * @brief 定时器生效：套用动作到 g_device_sta，并同步 MCU 与云端
 *
 * - 仅套用 timer->present 中置位的字段，未指定的字段保持不变；
 * - 与旧状态对比得到变化位掩码，将变化以最小属性集下发 MCU（SET_REQ）；
 * - 通过 colinkSendUpdate 上报云端，并通过 LAN mdns_update 同步局域网。
 */
void colink_apply_timer_action(const colink_light_timer *timer)
{
    if (!timer || !timer->enable) return;

    uint32_t present = timer->present;
    device_status_t old_status = g_device_sta;
    device_status_t *s = &g_device_sta;

    if (present & COLINK_TIMER_F_SWITCH)   s->fan.f_switch = timer->sta.fan.f_switch;
    if (present & COLINK_TIMER_F_MODE)     s->fan.f_mode = timer->sta.fan.f_mode;
    if (present & COLINK_TIMER_F_SPEED)    s->fan.f_speed = timer->sta.fan.f_speed;
    if (present & COLINK_TIMER_F_ROCK)     s->fan.f_rock = timer->sta.fan.f_rock;
    if (present & COLINK_TIMER_F_DIR)      s->fan.f_direction = timer->sta.fan.f_direction;

    if (present & COLINK_TIMER_L_SWITCH)   s->light.l_switch = timer->sta.light.l_switch;
    if (present & COLINK_TIMER_L_TYPE)     s->light.l_type = timer->sta.light.l_type;
    if (present & COLINK_TIMER_LW_SWITCH)  s->light.lw_switch = timer->sta.light.lw_switch;
    if (present & COLINK_TIMER_LC_SWITCH)  s->light.lc_switch = timer->sta.light.lc_switch;
    if (present & COLINK_TIMER_WHITE_BR)   s->light.white_br = timer->sta.light.white_br;
    if (present & COLINK_TIMER_WHITE_CT)   s->light.white_ct = timer->sta.light.white_ct;
    if (present & COLINK_TIMER_COLOR)      s->light.color = timer->sta.light.color;
    if (present & COLINK_TIMER_COLOR_BR)   s->light.color_br = timer->sta.light.color_br;
    if (present & COLINK_TIMER_SCENE_TYPE) s->light.scene_type = timer->sta.light.scene_type;
    if (present & COLINK_TIMER_SCENE_BR)   s->light.scene_br = timer->sta.light.scene_br;
    if (present & COLINK_TIMER_SCENE_TF)   s->light.scene_tf = timer->sta.light.scene_tf;
    if (present & COLINK_TIMER_SCENE_SP)   s->light.scene_sp = timer->sta.light.scene_sp;
    if (present & COLINK_TIMER_FADE_ON)    s->light.fade_on = timer->sta.light.fade_on;
    if (present & COLINK_TIMER_FADE_OFF)   s->light.fade_off = timer->sta.light.fade_off;

    uint32_t changes = json_compare_status(&old_status, &g_device_sta);
    if (changes == 0) {
        Log_i("[Timer] action produced no state change, skip sync\n");
        return;
    }

    /* 1) 下发 MCU：将变化字段转为串口属性，通过 SET_REQ 下发 */
    serial_attribute_t attrs[SERIAL_MAX_ATTRIBUTES];
    uint8_t attr_count = 0;
    if (json_build_changed_attrs(changes, &g_device_sta, attrs, &attr_count) == 0) {
        Log_i("[Timer] sending %d changed attrs via UART\n", attr_count);
        colink_uart_send_set_attrs(attrs, attr_count, COLINK_CMD_SRC_NET_UPD);
    }

    /* 2) 上报云端 + 局域网 */
    char *update = NULL;
    colink_cmd_json_packet("status", &update);
    if (update) {
        Log_i("[Timer] report new status to cloud: %s\n", update);
        colinkSendUpdate(update);
        //get_colink_lan_handle()->mdns_update((uint8_t *)update, (uint16_t)strlen(update));
        OS_Free(update);
    }
}

static int colink_plug_set_timeZone(cJSON *obj)
{
    cJSON *timeZone = NULL;

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    timeZone = cJSON_GetObjectItem(obj, "timeZone");

    get_colink_mcu_handle()->cfg.time_zone = (int)(timeZone->valuedouble*60);
    //ln_kv_set((const char *)DEVICE_COLINK_MCU_CFG, (void *)&get_colink_mcu_handle()->cfg, sizeof(mcu_usr_config_t));

    Log_i("time_zone %f", get_colink_mcu_handle()->cfg.time_zone);

    return 0;
}

static int colink_plug_set_TZ(cJSON *obj)
{
    cJSON *tz = NULL;
    cJSON *utc = NULL;
    cJSON *dst = NULL;
    cJSON *offset = NULL;
    cJSON *next_dst = NULL;
    cJSON *next_offset = NULL;
    COLINK_MCU_DRIVER_ADAPTER *mcu_drv =  get_colink_mcu_handle();

    if (!obj)
    {
        Log_e("parse json failed\r\n");
        return -1;
    }
    tz = cJSON_GetObjectItem(obj, "TZ");
    if(!tz)
        return -1;
    utc = cJSON_GetObjectItem(tz, "utc");
    get_colink_mcu_handle()->updat_timep(utc->valuestring);
    dst = cJSON_GetObjectItem(tz, "dst");
    offset = cJSON_GetObjectItem(tz, "offset");
    next_dst = cJSON_GetObjectItem(tz, "nextDst");
    next_offset = cJSON_GetObjectItem(tz, "nextOffset");

    mcu_drv->cfg.dst_mode = dst->valueint;
    mcu_drv->cfg.dst_offset = offset->valueint;
    if(next_dst)
        mcu_drv->cfg.dst_next = mcu_drv->utc_to_timep(next_dst->valuestring);
    if(next_offset)
        mcu_drv->cfg.dst_next_offset = next_offset->valueint;

    Log_i("%d, %d, %d, %d\r\n", mcu_drv->cfg.dst_mode, mcu_drv->cfg.dst_offset, mcu_drv->cfg.dst_next, mcu_drv->cfg.dst_next_offset);

    //ln_kv_set((const char *)DEVICE_COLINK_MCU_CFG, (void *)&get_colink_mcu_handle()->cfg, sizeof(mcu_usr_config_t));

    return 0;
}

int colink_light_set_timers(cJSON *obj)
{
    cJSON *json_root = obj;
    cJSON *timers_p = NULL;
    cJSON *mId = NULL;
    cJSON *one_timer_p = NULL;
    cJSON *timer_do_p = NULL;
    cJSON *type_p = NULL;
    cJSON *json_temp_p = NULL;
    uint8_t timer_num = 0;
    uint8_t i = 0;
    colink_light_timer cfg_timer;

    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }
    timers_p = cJSON_GetObjectItem(json_root, "timers");

    if (!timers_p)
    {
        Log_e("no timer item");
        return -1;
    }

    timer_num = cJSON_GetArraySize(timers_p);

    /* App 下发的 timers 为全量替换：先清空本地，再按新列表重建 */
    colink_light_tmr_clear();

    for (i = 0; i < timer_num; i++)
    {
        memset(&cfg_timer, 0, sizeof(cfg_timer));
        one_timer_p = cJSON_GetArrayItem(timers_p, i);

        mId = cJSON_GetObjectItem(one_timer_p, "mId");
        if (mId && mId->valuestring) {
            strncpy(cfg_timer.mid, mId->valuestring, sizeof(cfg_timer.mid) - 1);
            cfg_timer.mid[sizeof(cfg_timer.mid) - 1] = '\0';
        }
        Log_i("timer mid: %s", cfg_timer.mid);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "enabled");
        if (json_temp_p) {
            cfg_timer.enable = json_temp_p->valueint;
        }
        Log_i("timer enable: %d", cfg_timer.enable);

        /* type 优先用 "type"，兼容 "coolkit_timer_type" */
        type_p = cJSON_GetObjectItem(one_timer_p, "type");
        if (!type_p) {
            type_p = cJSON_GetObjectItem(one_timer_p, "coolkit_timer_type");
        }
        if (type_p && type_p->valuestring) {
            if (strcmp(type_p->valuestring, "once") == 0) {
                Log_i("timer type: once");
                cfg_timer.type = COLINK_LIGHT_TIMER_ONCE;
            } else if (strcmp(type_p->valuestring, "repeat") == 0) {
                Log_i("timer type: repeat");
                cfg_timer.type = COLINK_LIGHT_TIMER_REPEAT;
            } else if (strcmp(type_p->valuestring, "duration") == 0) {
                Log_i("timer type: duration");
                cfg_timer.type = COLINK_LIGHT_TIMER_DURATION;
            }
        }

        /* 解析 "do" 动作（风扇 + 灯光），填充 cfg_timer.sta 与 cfg_timer.present */
        timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
        colink_json_parse_timer_action(timer_do_p, &cfg_timer);

        /* 解析触发时间（once: ISO 时间戳；repeat: "分 时 * * 星期"） */
        json_temp_p = cJSON_GetObjectItem(one_timer_p, "atLocal");
        if (json_temp_p && json_temp_p->valuestring) {
            colink_light_parse_time(json_temp_p->valuestring, &cfg_timer);
        }
        Log_i("timer at: %d", cfg_timer.time);

        colink_light_tmr_insert(&cfg_timer);
    }

    /* 保存到本地 Flash，设备重启后可继续生效 */
    colink_light_tmr_save();

    return 0;
}


/* ========== MCU→Cloud 反向同步 ========== */

/**
 * @brief 将串口属性数组同步到 JSON 层设备状态
 * 
 * 从 serial_attribute_t[] 中提取值并更新 device_status_t 对应字段。
 * 串口层与 JSON 层枚举值天然对齐，可直接强转。
 * 
 * 注意：此函数只更新 attrs 中包含的字段，未出现的字段保持不变。
 */
int serial_attrs_map_to_dev_status(const serial_attribute_t *attrs, uint8_t attr_count,
                                    device_status_t *status)
{
    if (!attrs || !status || attr_count == 0) return -1;

    for (uint8_t i = 0; i < attr_count; i++) {
        const serial_attribute_t *a = &attrs[i];

        switch (a->attr_id) {
            case ATTR_TOTAL_SW:
                if (a->param_len >= 1) status->total_switch = (a->param[0] != 0);
                break;

            /* 灯光 */
            case ATTR_LIGHT_TOTAL_SW:
                if (a->param_len >= 1) status->light.l_switch = (a->param[0] != 0);
                break;
            case ATTR_LIGHT_MODE:
                if (a->param_len >= 1) status->light.l_type = (light_type_t)a->param[0];
                break;
            case ATTR_WHITE_LIGHT_SW:
                if (a->param_len >= 1) status->light.lw_switch = (a->param[0] != 0);
                break;
            case ATTR_COLOR_LIGHT_SW:
                if (a->param_len >= 1) status->light.lc_switch = (a->param[0] != 0);
                break;
            case ATTR_WHITE_LIGHT_CFG:
                if (a->param_len >= 2) {
                    status->light.white_br = a->param[0];
                    status->light.white_ct = a->param[1];
                }
                break;
            case ATTR_COLOR_LIGHT_CFG:
                if (a->param_len >= 4) {
                    status->light.color.r = a->param[0];
                    status->light.color.g = a->param[1];
                    status->light.color.b = a->param[2];
                    status->light.color_br = a->param[3];
                }
                break;
            case ATTR_FADE_ON:
                if (a->param_len >= 1) status->light.fade_on = (float)a->param[0] / 10.0f;
                break;
            case ATTR_FADE_OFF:
                if (a->param_len >= 1) status->light.fade_off = (float)a->param[0] / 10.0f;
                break;
            case ATTR_SCENE_SWITCH:
                if (a->param_len >= 1) status->light.scene_type = (scene_type_t)a->param[0];
                break;
            case ATTR_SCENE_CONFIG:
                /* 格式: scene_type(1) + br(1) + tf(1) + sp(1) + color_num(1) + colors(n*3) */
                if (a->param_len >= 5) {
                    status->light.scene_type = (scene_type_t)a->param[0];
                    status->light.scene_br = a->param[1];
                    status->light.scene_tf = a->param[2];
                    status->light.scene_sp = a->param[3];
                    status->light.scene_color_num = a->param[4];
                    int clr_count = a->param[4];
                    if (clr_count > JSON_MAX_COLOR_COUNT) clr_count = JSON_MAX_COLOR_COUNT;
                    int idx = 5;
                    for (int j = 0; j < clr_count && idx + 2 < a->param_len; j++) {
                        status->light.scene_colors[j].r = a->param[idx++];
                        status->light.scene_colors[j].g = a->param[idx++];
                        status->light.scene_colors[j].b = a->param[idx++];
                    }
                    /* 清空超出本次使用数量的残留颜色，避免旧数据干扰对比 */
                    for (int j = clr_count; j < JSON_MAX_COLOR_COUNT; j++)
                        memset(&status->light.scene_colors[j], 0, sizeof(rgb_color_t));
                }
                break;
            case ATTR_LIGHT_COUNTDOWN_EN:
                if (a->param_len >= 1) status->light.l_countdown_enable = (a->param[0] != 0);
                break;
            case ATTR_LIGHT_COUNTDOWN:
                // 串口协议单位: 分钟, JSON层: time=秒, select=分钟
                if (a->param_len >= 4) {
                    uint32_t cd_min = (((uint32_t)a->param[0] << 24) |
                                       ((uint32_t)a->param[1] << 16) |
                                       ((uint32_t)a->param[2] << 8)  |
                                        (uint32_t)a->param[3]);
                    status->light.l_countdown_time = cd_min * 60;
                    status->light.l_countdown_select = (uint16_t)cd_min;
                }
                break;

            /* 风扇 */
            case ATTR_FAN_SW:
                if (a->param_len >= 1) status->fan.f_switch = (a->param[0] != 0);
                break;
            case ATTR_FAN_MODE:
                if (a->param_len >= 1) status->fan.f_mode = (fan_mode_t)a->param[0];
                break;
            case ATTR_FAN_SPEED:
                if (a->param_len >= 1) status->fan.f_speed = a->param[0];
                break;
            case ATTR_FAN_ROCK:
                if (a->param_len >= 1) status->fan.f_rock = (a->param[0] != 0);
                break;
            case ATTR_FAN_DIR:
                if (a->param_len >= 1) status->fan.f_direction = (fan_direction_t)a->param[0];
                break;
            case ATTR_FAN_COUNTDOWN_EN:
                if (a->param_len >= 1) status->fan.f_countdown_enable = (a->param[0] != 0);
                break;
            case ATTR_FAN_COUNTDOWN:
                // 串口协议单位: 分钟, JSON层: time=秒, select=分钟
                if (a->param_len >= 4) {
                    uint32_t cd_min = (((uint32_t)a->param[0] << 24) |
                                       ((uint32_t)a->param[1] << 16) |
                                       ((uint32_t)a->param[2] << 8)  |
                                        (uint32_t)a->param[3]);
                    status->fan.f_countdown_time = cd_min * 60;
                    status->fan.f_countdown_select = (uint16_t)cd_min;
                }
                break;

            /* 上电反应 */
            case ATTR_FAN_STARTUP:
                // 规范: fStartup + fMode + fSpeed + fSwitch
                if (a->param_len >= 1) {
                    status->f_startup = (startup_t)a->param[0];
                    if (a->param[0] == STARTUP_CUSTOM && a->param_len >= 4) {
                        status->f_startup_custom.f_mode  = (fan_mode_t)a->param[1];
                        status->f_startup_custom.f_speed = a->param[2];
                        status->f_startup_custom.f_switch = (a->param[3] != 0);
                    }
                }
                break;
            case ATTR_LIGHT_STARTUP:
                // 规范: lStartup + lSwitch + lType + lcwSwitch + param1~6 (变长, 按lType不同)
                // 简化处理: 仅解析启动策略 + 常用字段
                if (a->param_len >= 1) {
                    status->l_startup = (startup_t)a->param[0];
                    if (a->param[0] == STARTUP_CUSTOM && a->param_len >= 4) {
                        status->l_startup_custom.l_switch = (a->param[1] != 0);
                        status->l_startup_custom.l_type   = (light_type_t)a->param[2];
                        // lcwSwitch: bit0=白光开关, bit1=彩光开关
                        if (a->param_len >= 5) {
                            status->l_startup_custom.lw_switch = ((a->param[3] & 0x01) != 0);
                            status->l_startup_custom.lc_switch = ((a->param[3] & 0x02) != 0);
                        }
                        // 按 lType 解析 param1~6 (offset+4)
                        if (a->param_len >= 6) {
                            uint8_t *p = &a->param[4];  // param1~6 starts here
                            switch (a->param[2]) {
                                case L_TYPE_WHITE:       // 白光: param1=whiteBr, param2=ct
                                    if (a->param_len >= 6) {
                                        status->l_startup_custom.white_br = p[0];
                                        status->l_startup_custom.white_ct = p[1];
                                    }
                                    break;
                                case L_TYPE_COLOR:       // 彩光: param1=colorBr, param2=R, param3=G, param4=B
                                    if (a->param_len >= 8) {
                                        status->l_startup_custom.color_br = p[0];
                                        status->l_startup_custom.color.r = p[1];
                                        status->l_startup_custom.color.g = p[2];
                                        status->l_startup_custom.color.b = p[3];
                                    }
                                    break;
                                case L_TYPE_WHITE_COLOR: // 白光+彩光: param1=whiteBr, param2=ct, param3=colorBr, param4=R, param5=G, param6=B
                                    if (a->param_len >= 10) {
                                        status->l_startup_custom.white_br = p[0];
                                        status->l_startup_custom.white_ct = p[1];
                                        status->l_startup_custom.color_br = p[2];
                                        status->l_startup_custom.color.r = p[3];
                                        status->l_startup_custom.color.g = p[4];
                                        status->l_startup_custom.color.b = p[5];
                                    }
                                    break;
                                case L_TYPE_SCENE:       // 情景: param1=sceneType
                                    if (a->param_len >= 5) {
                                        status->l_startup_custom.white_br = p[0];  // sceneType暂存
                                    }
                                    break;
                                default:
                                    break;
                            }
                        }
                    }
                }
                break;

            /* 模式开关 */
            case ATTR_MUTE:
                if (a->param_len >= 1) status->mute = (a->param[0] != 0);
                break;
            case ATTR_ANTI_THEFT:
                if (a->param_len >= 1) status->anti_theft = (a->param[0] != 0);
                break;
            case ATTR_DND:
                if (a->param_len >= 1) status->dnd = (a->param[0] != 0);
                break;

            default:
                /* 未知属性 ID，忽略 */
                break;
        }
    }

    /*
     * 按协议逻辑关系派生开关状态:
     *   灯总开关 = 白光灯开 || 彩光灯开
     *   设备总开关 = 灯总开关 || 风扇开
     * 仅当本帧包含相应开关属性时才派生: MCU上报白光/彩光灯状态时总开关必须跟随;
     * 若MCU仅上报总开关(未带子灯状态), 则信任其上报值不被未知子灯状态覆盖
     */
    {
        bool has_light_sub_sw = false;
        bool has_switch = false;

        for (uint8_t i = 0; i < attr_count; i++) {
            switch (attrs[i].attr_id) {
                case ATTR_WHITE_LIGHT_SW:
                case ATTR_COLOR_LIGHT_SW:
                    has_light_sub_sw = true;
                    has_switch = true;
                    break;
                case ATTR_LIGHT_TOTAL_SW:
                case ATTR_FAN_SW:
                    has_switch = true;
                    break;
                default:
                    break;
            }
        }

        if (has_light_sub_sw) {
            status->light.l_switch = status->light.lw_switch || status->light.lc_switch;
        }
        if (has_switch) {
            status->total_switch = status->light.l_switch || status->fan.f_switch;
        }
    }

    return 0;
}

/**
 * @brief 将串口能力集属性(0x95~0x99)映射到设备能力结构
 *
 * 仅更新 attrs 中出现的能力字段，未出现的字段保持不变。
 * 语义：能力集合字段表达的是"设备是否支持某功能"(true/false)，
 * 与 device_status_t 中同名/同义字段(表达"当前开关状态")含义不同、互不影响。
 *
 * @param attrs 串口属性数组
 * @param attr_count 属性数量
 * @param caps  设备能力结构指针（输出，一般为 &g_dev_cap）
 */
static void serial_attrs_update_capabilities(const serial_attribute_t *attrs, uint8_t attr_count,
                                              device_capabilities_t *caps)
{
    if (!attrs || !caps || attr_count == 0) return;
    LOG(LOG_LVL_INFO, "serial_attrs_update_capabilities");

    for (uint8_t i = 0; i < attr_count; i++) {
        const serial_attribute_t *a = &attrs[i];

        switch (a->attr_id) {
            case ATTR_CAP_TOTAL:   /* 设备通用能力集 */
                if (a->param_len >= 4) {
                    caps->total_control = (a->param[0] != 0);
                    caps->mute          = (a->param[1] != 0);
                    caps->anti_theft    = (a->param[2] != 0);
                    caps->dnd           = (a->param[3] != 0);
                }
                break;

            case ATTR_CAP_LIGHT:   /* 灯通用能力集: uint8*5 + uint16*4 */
                if (a->param_len >= 13) {
                    caps->light.l_total_control = (a->param[0] != 0);
                    caps->light.model           = a->param[1];
                    caps->light.light_relations = a->param[2];
                    caps->light.timer           = (a->param[3] != 0);
                    caps->light.start_up        = a->param[4];
                    caps->light.fade_max        = (uint16_t)((a->param[5]  << 8) | a->param[6]);
                    caps->light.fade_min        = (uint16_t)((a->param[7]  << 8) | a->param[8]);
                    caps->light.countdown_max   = (uint16_t)((a->param[9]  << 8) | a->param[10]);
                    caps->light.countdown_min   = (uint16_t)((a->param[11] << 8) | a->param[12]);
                }
                break;

            case ATTR_CAP_WHITE:   /* 白光专用能力集: uint8*3 + uint16*2 */
                if (a->param_len >= 7) {
                    caps->light.white_light.control = (a->param[0] != 0);
                    caps->light.white_light.bright  = (a->param[1] != 0);
                    caps->light.white_light.tem     = (a->param[2] != 0);
                    caps->light.white_light.tem_max = (uint16_t)((a->param[3] << 8) | a->param[4]);
                    caps->light.white_light.tem_min = (uint16_t)((a->param[5] << 8) | a->param[6]);
                }
                break;

            case ATTR_CAP_COLOR:   /* 彩光专用能力集: uint8*3 */
                if (a->param_len >= 3) {
                    caps->light.color_light.control   = (a->param[0] != 0);
                    caps->light.color_light.bright    = (a->param[1] != 0);
                    caps->light.color_light.set_color = (a->param[2] != 0);
                }
                break;

            case ATTR_CAP_FAN:     /* 风扇通用能力集: uint8*8 + uint16*2 */
                if (a->param_len >= 12) {
                    caps->fan.control      = (a->param[0] != 0);
                    caps->fan.wind         = a->param[1];
                    caps->fan.speed_min    = a->param[2];
                    caps->fan.speed_max    = a->param[3];
                    caps->fan.rock         = (a->param[4] != 0);
                    caps->fan.airflow      = (a->param[5] != 0);
                    caps->fan.timer        = (a->param[6] != 0);
                    caps->fan.start_up     = a->param[7];
                    caps->fan.countdown_max = (uint16_t)((a->param[8]  << 8) | a->param[9]);
                    caps->fan.countdown_min = (uint16_t)((a->param[10] << 8) | a->param[11]);
                }
                break;

            default:
                break;
        }
    }
}

/**
 * @brief MCU→Cloud 能力集上报入口
 *
 * 解析 MCU 通过串口能力集指令(0x95~0x99)上报的能力并更新 g_dev_cap。
 * 当能力发生变化时，自动重新上报设备能力到云端，保证云端与 MCU 一致。
 * 仅处理能力集属性，可作为 IND_REQ 处理流程的一部分直接调用。
 *
 * @param attrs 串口属性数组
 * @param attr_count 属性数量
 */
void colink_uart_attrs_to_capabilities(const serial_attribute_t *attrs, uint8_t attr_count)
{
    if (!attrs || attr_count == 0) return;
    Log_i("colink_uart_attrs_to_capabilities");

    /* 仅当本帧含能力集属性时才处理，避免无谓拷贝 */
    bool has_cap = false;
    for (uint8_t i = 0; i < attr_count; i++) {
        if (attrs[i].attr_id >= ATTR_CAP_TOTAL && attrs[i].attr_id <= ATTR_CAP_FAN) {
            has_cap = true;
            break;
        }
    }
    if (!has_cap) return;

    device_capabilities_t old_cap = g_dev_cap;
    serial_attrs_update_capabilities(attrs, attr_count, &g_dev_cap);

    if (memcmp(&old_cap, &g_dev_cap, sizeof(device_capabilities_t)) != 0) {
        Log_i("[Cap] device capabilities updated by MCU, re-reporting to cloud\n");
        char *update = NULL;
        colink_cmd_json_packet("capabilities", &update);
        if (update) {
            colinkSendUpdate(update);
            OS_Free(update);
        }
    }
}

/**
 * @brief MCU→Cloud 功能设置命令入口
 *
 *
 * @param attrs 串口属性数组
 * @param attr_count 属性数量
 */
void colink_uart_attrs_to_cmd(const serial_attribute_t *attrs, uint8_t attr_count)
{
    if (!attrs || attr_count == 0) return;
    serial_attribute_t rsp_attrs;
    uint8_t rsp_attr_count = 1;
    Log_i("colink_uart_attrs_to_cmd");
    LOG(LOG_LVL_INFO, "colink_uart_attrs_to_cmd");

    for (uint8_t i = 0; i < attr_count; i++) {
        const serial_attribute_t *a = &attrs[i];
        Log_i("[Cmd] device cmd updated by MCU %0x", a->attr_id);

        switch (a->attr_id) {
            case ATTR_HEARTBEAT:
                rsp_attrs.attr_id = ATTR_HEARTBEAT;
                rsp_attrs.param_len = 0x01;
                rsp_attrs.param[0] = 0x01;
                colink_uart_send_set_attrs(&rsp_attrs, rsp_attr_count, COLINK_CMD_SRC_NET_UPD);
                break;
            case ATTR_PAIR_NETWORK:
                if(1 == a->param[0]) {
                    get_colink_mcu_handle()->reset_factory();
                } else if(0 == a->param[0]) {
                    get_colink_ble_handle()->stop();
                }
                break;
        }
    }
}

/**
 * @brief 将变更位掩码 + JSON 层状态 转换为最小 JSON 字符串
 * 
 * 仅生成 changes 中标记为"已变化"的字段。
 * 返回的 json_out 由调用方通过 cJSON_free 释放。
 */
int json_generate_changed_status(uint32_t changes, const device_status_t *status,
                                  char **json_out)
{
    if (!status || !json_out || changes == 0) return -1;

    cJSON *root = cJSON_CreateObject();
    if (!root) return -1;

    /* 设备总开关 */
    if (changes & COLINK_CHG_TOTAL_SW)
        cJSON_AddBoolToObject(root, "totalSwitch", status->total_switch);

    /* 灯光 */
    if (changes & COLINK_CHG_LIGHT_TOTAL_SW)
        cJSON_AddBoolToObject(root, "lSwitch", status->light.l_switch);

    if (changes & COLINK_CHG_LIGHT_MODE) {
        const char *ltype_str[] = {"white", "color", "scene", "white_and_color"};
        cJSON_AddStringToObject(root, "lType", ltype_str[status->light.l_type]);
    }

    if (changes & COLINK_CHG_WHITE_LIGHT_SW)
        cJSON_AddBoolToObject(root, "lwSwitch", status->light.lw_switch);

    if (changes & COLINK_CHG_COLOR_LIGHT_SW)
        cJSON_AddBoolToObject(root, "lcSwitch", status->light.lc_switch);

    if (changes & COLINK_CHG_WHITE_LIGHT_CFG) {
        cJSON_AddNumberToObject(root, "whiteBr", status->light.white_br);
        cJSON_AddNumberToObject(root, "whiteCt", status->light.white_ct);
    }

    if (changes & COLINK_CHG_COLOR_LIGHT_CFG) {
        cJSON *color = cJSON_CreateObject();
        if (color) {
            cJSON_AddItemToObject(root, "color", color);
            cJSON_AddNumberToObject(color, "r", status->light.color.r);
            cJSON_AddNumberToObject(color, "g", status->light.color.g);
            cJSON_AddNumberToObject(color, "b", status->light.color.b);
        }
        cJSON_AddNumberToObject(root, "colorBr", status->light.color_br);
    }

    if (changes & COLINK_CHG_FADE_ON)
        cJSON_AddNumberToObject(root, "fadeOn", status->light.fade_on);

    if (changes & COLINK_CHG_FADE_OFF)
        cJSON_AddNumberToObject(root, "fadeOff", status->light.fade_off);

    if (changes & COLINK_CHG_SCENE_TYPE) {
        const char *scene_str[] = {"bright", "goodNight", "read", "nightLight",
                                   "party", "leisure", "soft", "colorful"};
        cJSON_AddStringToObject(root, "sceneType", scene_str[status->light.scene_type]);
    }

    if (changes & COLINK_CHG_SCENE_CONFIG) {
        const char *scene_str[] = {"bright", "goodNight", "read", "nightLight",
                                   "party", "leisure", "soft", "colorful"};
        cJSON *scene_obj = cJSON_CreateObject();
        if (scene_obj) {
            cJSON_AddItemToObject(root, scene_str[status->light.scene_type], scene_obj);
            cJSON_AddNumberToObject(scene_obj, "br", status->light.scene_br);
            cJSON_AddNumberToObject(scene_obj, "tf", status->light.scene_tf);
            cJSON_AddNumberToObject(scene_obj, "sp", status->light.scene_sp);
            cJSON *colors = cJSON_CreateArray();
            if (colors) {
                cJSON_AddItemToObject(scene_obj, "colorList", colors);
                for (int j = 0; j < status->light.scene_color_num && j < JSON_MAX_COLOR_COUNT; j++) {
                    cJSON *c = cJSON_CreateObject();
                    if (c) {
                        cJSON_AddItemToArray(colors, c);
                        cJSON_AddNumberToObject(c, "r", status->light.scene_colors[j].r);
                        cJSON_AddNumberToObject(c, "g", status->light.scene_colors[j].g);
                        cJSON_AddNumberToObject(c, "b", status->light.scene_colors[j].b);
                    }
                }
            }
        }
    }

    if (changes & COLINK_CHG_LIGHT_COUNTDOWN_EN)
        cJSON_AddBoolToObject(root, "lCountdownEnable", status->light.l_countdown_enable);

    if (changes & COLINK_CHG_LIGHT_COUNTDOWN) {
        cJSON_AddNumberToObject(root, "lCountdownTime", status->light.l_countdown_time);
        cJSON_AddNumberToObject(root, "lCountdownSelect", status->light.l_countdown_select);
    }

    /* 风扇 */
    if (changes & COLINK_CHG_FAN_SW)
        cJSON_AddBoolToObject(root, "fSwitch", status->fan.f_switch);

    if (changes & COLINK_CHG_FAN_MODE) {
        const char *fmode_str[] = {"comfort", "nature", "manual", "sleep"};
        cJSON_AddStringToObject(root, "fMode", fmode_str[status->fan.f_mode]);
    }

    if (changes & COLINK_CHG_FAN_SPEED)
        cJSON_AddNumberToObject(root, "fSpeed", status->fan.f_speed);

    if (changes & COLINK_CHG_FAN_ROCK)
        cJSON_AddBoolToObject(root, "fRock", status->fan.f_rock);

    if (changes & COLINK_CHG_FAN_DIR) {
        const char *fdir_str[] = {"reverse", "forward"};
        cJSON_AddStringToObject(root, "fDirection", fdir_str[status->fan.f_direction]);
    }

    if (changes & COLINK_CHG_FAN_COUNTDOWN_EN)
        cJSON_AddBoolToObject(root, "fCountdownEnable", status->fan.f_countdown_enable);

    if (changes & COLINK_CHG_FAN_COUNTDOWN) {
        cJSON_AddNumberToObject(root, "fCountdownTime", status->fan.f_countdown_time);
        cJSON_AddNumberToObject(root, "fCountdownSelect", status->fan.f_countdown_select);
    }

    /* 上电反应（需用 startup_to_index 转换 bitmask 值到索引） */
    if (changes & COLINK_CHG_FAN_STARTUP) {
        const char *startup_str[] = {"off", "on", "stay", "toggle", "custom"};
        cJSON_AddStringToObject(root, "fStartup", startup_str[startup_to_index(status->f_startup)]);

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
    }

    if (changes & COLINK_CHG_LIGHT_STARTUP) {
        const char *startup_str[] = {"off", "on", "stay", "toggle", "custom"};
        cJSON_AddStringToObject(root, "lStartup", startup_str[startup_to_index(status->l_startup)]);

        if (status->l_startup == STARTUP_CUSTOM) {
            cJSON *l_custom = cJSON_CreateObject();
            if (l_custom) {
                cJSON_AddItemToObject(root, "lStartupCustom", l_custom);
                cJSON_AddBoolToObject(l_custom, "lSwitch", status->l_startup_custom.l_switch);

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
    }

    /* 模式开关 */
    if (changes & COLINK_CHG_MUTE)
        cJSON_AddBoolToObject(root, "mute", status->mute);
    if (changes & COLINK_CHG_ANTI_THEFT)
        cJSON_AddBoolToObject(root, "antiTheft", status->anti_theft);
    if (changes & COLINK_CHG_DND)
        cJSON_AddBoolToObject(root, "dnd", status->dnd);

    /* 序列化为 JSON 字符串 */
    *json_out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    return (*json_out != NULL) ? 0 : -1;
}

/**
 * @brief MCU→Cloud 上报入口
 * 
 * 完整流程：串口属性 → 更新 JSON 状态 → 对比变化 → 构建最小 JSON → colinkSendUpdate
 */
void colink_uart_attrs_to_cloud(const serial_attribute_t *attrs, uint8_t attr_count)
{
    if (!attrs || attr_count == 0) return;

    Log_i("[Cloud] MCU reported %d changed attrs\n", attr_count);
    LOG(LOG_LVL_INFO, "colink_uart_attrs_to_cloud");

    /* Step 1: 快照旧状态 */
    device_status_t old_status = g_device_sta;

    /* Step 2: 将串口属性映射到 JSON 层状态 */
    if (serial_attrs_map_to_dev_status(attrs, attr_count, &g_device_sta) != 0) {
        Log_i("[Cloud] map attrs to dev status failed\n");
        return;
    }

    /* Step 3: 对比新旧状态，仅提取变化部分 */
    uint32_t changes = json_compare_status(&old_status, &g_device_sta);

    if (changes == 0) {
        Log_i("[Cloud] no changes detected, skip cloud update\n");
        return;
    }

    /* Step 4: 将变化字段转为最小 JSON */
    char *json_str = NULL;
    if (json_generate_changed_status(changes, &g_device_sta, &json_str) != 0 || !json_str) {
        Log_i("[Cloud] generate changed json failed\n");
        return;
    }

    Log_i("[Cloud] sending update: %s\n", json_str);

    /* Step 5: 上报云端 */
    colinkSendUpdate(json_str);

    cJSON_free(json_str);
}



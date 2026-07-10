/**
 * @file colink_proto_bridge.c
 * @brief 协议桥接层实现 - 优化版
 * 
 * 优化设计：
 * 1. JSON字符串 -> device_status_t (使用json_parse_command)
 * 2. device_status_t <-> serial_device_status_t (直接结构体转换)
 * 3. serial_device_status_t -> serial_attribute_t (使用serial_status_to_attrs)
 * 
 * 避免重复解析，提高效率和代码清晰度
 * 
 * @author CodeBuddy
 * @date 2026-07-02 (优化: 2026-07-03)
 */

#include "colink_proto_bridge.h"
#include <stdlib.h>
#include <string.h>

/* ========== 核心转换函数实现 ========== */

/**
 * @brief 将JSON设备状态结构体转换为串口设备状态结构体
 */
int bridge_json_status_to_serial_status(const device_status_t *json_status,
                                        serial_device_status_t *serial_status) {
    if (!json_status || !serial_status) {
        return -1;
    }
    
    /* 开关状态转换 */
    serial_status->light_total_sw = json_status->light.l_switch ? 1 : 0;
    serial_status->white_light_sw = json_status->light.lw_switch ? 1 : 0;
    serial_status->color_light_sw = json_status->light.lc_switch ? 1 : 0;
    serial_status->fan_sw = json_status->fan.f_switch ? 1 : 0;
    
    /* 白光配置转换 */
    serial_status->white_br = json_status->light.white_br;
    serial_status->white_ct = json_status->light.white_ct;
    
    /* 彩光配置转换 */
    serial_status->color_r = json_status->light.color.r;
    serial_status->color_g = json_status->light.color.g;
    serial_status->color_b = json_status->light.color.b;
    serial_status->color_br = json_status->light.color_br;
    
    /* 渐变时间转换（JSON是秒，串口是0.1秒） */
    serial_status->fade_on = (uint8_t)(json_status->light.fade_on * 10);
    serial_status->fade_off = (uint8_t)(json_status->light.fade_off * 10);
    
    /* 风扇状态转换 */
    serial_status->fan_speed = json_status->fan.f_speed;
    serial_status->fan_mode = (uint8_t)json_status->fan.f_mode;
    serial_status->fan_rock = json_status->fan.f_rock ? 1 : 0;
    serial_status->fan_dir = (uint8_t)json_status->fan.f_direction;
    
    /* 情景类型转换（枚举值直接对应） */
    serial_status->scene_type = (uint8_t)json_status->light.scene_type;
    
    /* 灯光模式转换（枚举值直接对应） */
    serial_status->light_mode = (uint8_t)json_status->light.l_type;
    
    /* 功能模式转换 */
    serial_status->mute = json_status->mute ? 1 : 0;
    serial_status->anti_theft = json_status->anti_theft ? 1 : 0;
    serial_status->dnd = json_status->dnd ? 1 : 0;
    
    /* 倒计时转换（JSON层 select字段单位为分钟，串口层也是分钟） */
    serial_status->light_countdown_en = json_status->light.l_countdown_enable ? 1 : 0;
    serial_status->light_countdown = json_status->light.l_countdown_select;
    serial_status->fan_countdown_en = json_status->fan.f_countdown_enable ? 1 : 0;
    serial_status->fan_countdown = json_status->fan.f_countdown_select;
    
    return 0;
}

/**
 * @brief 将串口设备状态结构体转换为JSON设备状态结构体
 */
int bridge_serial_status_to_json_status(const serial_device_status_t *serial_status,
                                        device_status_t *json_status) {
    if (!serial_status || !json_status) {
        return -1;
    }
    
    /* 开关状态转换 */
    json_status->light.l_switch = serial_status->light_total_sw > 0;
    json_status->light.lw_switch = serial_status->white_light_sw > 0;
    json_status->light.lc_switch = serial_status->color_light_sw > 0;
    json_status->fan.f_switch = serial_status->fan_sw > 0;
    json_status->total_switch = (serial_status->light_total_sw > 0) || (serial_status->fan_sw > 0);
    
    /* 白光配置转换 */
    json_status->light.white_br = serial_status->white_br;
    json_status->light.white_ct = serial_status->white_ct;
    
    /* 彩光配置转换 */
    json_status->light.color.r = serial_status->color_r;
    json_status->light.color.g = serial_status->color_g;
    json_status->light.color.b = serial_status->color_b;
    json_status->light.color_br = serial_status->color_br;
    
    /* 渐变时间转换（串口是0.1秒，JSON是秒） */
    json_status->light.fade_on = serial_status->fade_on / 10.0f;
    json_status->light.fade_off = serial_status->fade_off / 10.0f;
    
    /* 风扇状态转换 */
    json_status->fan.f_speed = serial_status->fan_speed;
    json_status->fan.f_mode = (fan_mode_t)serial_status->fan_mode;
    json_status->fan.f_rock = serial_status->fan_rock > 0;
    json_status->fan.f_direction = (fan_direction_t)serial_status->fan_dir;
    
    /* 情景类型转换（枚举值直接对应） */
    json_status->light.scene_type = (scene_type_t)serial_status->scene_type;
    
    /* 灯光模式转换（枚举值直接对应） */
    json_status->light.l_type = (light_type_t)serial_status->light_mode;
    
    /* 功能模式转换 */
    json_status->mute = serial_status->mute > 0;
    json_status->anti_theft = serial_status->anti_theft > 0;
    json_status->dnd = serial_status->dnd > 0;
    
    /* 倒计时转换（串口单位:分钟, JSON层: time=秒, select=分钟） */
    json_status->light.l_countdown_enable = serial_status->light_countdown_en > 0;
    json_status->light.l_countdown_time = serial_status->light_countdown * 60;
    json_status->light.l_countdown_select = serial_status->light_countdown;
    json_status->fan.f_countdown_enable = serial_status->fan_countdown_en > 0;
    json_status->fan.f_countdown_time = serial_status->fan_countdown * 60;
    json_status->fan.f_countdown_select = serial_status->fan_countdown;
    
    return 0;
}

/* ========== 完整流程封装 ========== */

/**
 * @brief 完整流程1：JSON字符串 -> 串口帧
 */
int bridge_json_to_serial_frame(const char *json_str, 
                                serial_frame_t *frame,
                                uint8_t tseq) {
    if (!json_str || !frame) {
        return -1;
    }
    
    /* 步骤1：解析JSON字符串到JSON设备状态结构体 */
    device_status_t json_status;
    json_init_status(&json_status);
    
    if (json_parse_command(json_str, &json_status) != 0) {
        Log_i("Error: Failed to parse JSON command\n");
        return -1;
    }
    
    Log_i("Step 1: JSON parsed to structure\n");
    json_print_status(&json_status);
    
    /* 步骤2：转换JSON结构体为串口结构体 */
    serial_device_status_t serial_status;
    memset(&serial_status, 0, sizeof(serial_status));
    
    if (bridge_json_status_to_serial_status(&json_status, &serial_status) != 0) {
        Log_i("Error: Failed to convert JSON status to serial status\n");
        return -1;
    }
    
    Log_i("\nStep 2: Converted to serial status\n");
    Log_i("  light_total_sw=%d, fan_sw=%d\n", 
           serial_status.light_total_sw, serial_status.fan_sw);
    Log_i("  white_br=%d, white_ct=%d\n",
           serial_status.white_br, serial_status.white_ct);
    
    /* 步骤3：将串口结构体转换为属性列表 */
    serial_attribute_t attrs[SERIAL_MAX_ATTRIBUTES];
    int attr_count = bridge_serial_status_to_attrs(&serial_status, attrs, SERIAL_MAX_ATTRIBUTES);
    
    if (attr_count <= 0) {
        Log_i("Error: Failed to convert serial status to attributes\n");
        return -1;
    }
    
    Log_i("\nStep 3: Converted to %d serial attributes\n", attr_count);
    
    /* 步骤4：创建串口帧 */
    serial_init_frame(frame);
    if (serial_create_set_req(frame, tseq, attrs, attr_count) != 0) {
        Log_i("Error: Failed to create serial frame\n");
        return -1;
    }
    
    if (serial_build_frame(frame) != 0) {
        Log_i("Error: Failed to build serial frame\n");
        return -1;
    }
    
    Log_i("\nStep 4: Serial frame created (length=%d)\n", frame->frame_len);
    
    return 0;
}

/**
 * @brief 完整流程2：串口属性 -> JSON字符串
 */
int bridge_serial_attrs_to_json_string(const serial_attribute_t *attrs,
                                       int attr_count,
                                       char *json_str,
                                       size_t buf_size) {
    if (!attrs || attr_count <= 0 || !json_str || buf_size == 0) {
        return -1;
    }
    
    /* 步骤1：将串口属性转换为串口结构体 */
    serial_device_status_t serial_status;
    memset(&serial_status, 0, sizeof(serial_status));
    
    if (bridge_serial_attrs_to_status(attrs, attr_count, &serial_status) != 0) {
        Log_i("Error: Failed to convert attributes to serial status\n");
        return -1;
    }
    
    Log_i("Step 1: Serial attributes converted to status structure\n");
    
    /* 步骤2：转换串口结构体为JSON结构体 */
    device_status_t json_status;
    memset(&json_status, 0, sizeof(json_status));
    
    if (bridge_serial_status_to_json_status(&serial_status, &json_status) != 0) {
        Log_i("Error: Failed to convert serial status to JSON status\n");
        return -1;
    }
    
    Log_i("Step 2: Serial status converted to JSON structure\n");
    json_print_status(&json_status);
    
    /* 步骤3：生成JSON字符串 */
    if (json_generate_status(&json_status, json_str, buf_size) != 0) {
        Log_i("Error: Failed to generate JSON string\n");
        return -1;
    }
    
    Log_i("\nStep 3: JSON string generated\n");
    Log_i("JSON: %s\n", json_str);
    
    return 0;
}

/**
 * @brief 完整流程3：串口帧 -> JSON字符串
 */
int bridge_serial_frame_to_json_string(const uint8_t *frame_data,
                                       uint8_t frame_len,
                                       char *json_str,
                                       size_t buf_size) {
    if (!frame_data || frame_len == 0 || !json_str || buf_size == 0) {
        return -1;
    }
    
    /* 步骤1：解析串口帧 */
    serial_frame_t frame;
    memset(&frame, 0, sizeof(frame));
    
    if (serial_parse_frame(frame_data, frame_len, &frame) != 0) {
        Log_i("Error: Failed to parse serial frame\n");
        return -1;
    }
    
    Log_i("Step 1: Serial frame parsed (%d attributes)\n", frame.attr_count);
    
    /* 步骤2：将属性转换为JSON字符串 */
    if (bridge_serial_attrs_to_json_string(frame.attrs, frame.attr_count, 
                                          json_str, buf_size) != 0) {
        return -1;
    }
    
    return 0;
}

/* ========== 辅助函数实现 ========== */

/**
 * @brief 将串口设备状态转换为属性列表
 */
int bridge_serial_status_to_attrs(const serial_device_status_t *serial_status,
                                  serial_attribute_t *attrs,
                                  int max_attrs) {
    if (!serial_status || !attrs || max_attrs <= 0) {
        return -1;
    }
    
    int attr_count = 0;
    
    /* 开关类属性 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_LIGHT_TOTAL_SW;
        attrs[attr_count].param[0] = serial_status->light_total_sw;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_WHITE_LIGHT_SW;
        attrs[attr_count].param[0] = serial_status->white_light_sw;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_COLOR_LIGHT_SW;
        attrs[attr_count].param[0] = serial_status->color_light_sw;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FAN_SW;
        attrs[attr_count].param[0] = serial_status->fan_sw;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    /* 白光配置 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_WHITE_LIGHT_CFG;
        attrs[attr_count].param[0] = serial_status->white_br;
        attrs[attr_count].param[1] = serial_status->white_ct;
        attrs[attr_count].param_len = 2;
        attr_count++;
    }
    
    /* 彩光配置 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_COLOR_LIGHT_CFG;
        attrs[attr_count].param[0] = serial_status->color_r;
        attrs[attr_count].param[1] = serial_status->color_g;
        attrs[attr_count].param[2] = serial_status->color_b;
        attrs[attr_count].param[3] = serial_status->color_br;
        attrs[attr_count].param_len = 4;
        attr_count++;
    }
    
    /* 渐变时间 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FADE_ON;
        attrs[attr_count].param[0] = serial_status->fade_on;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FADE_OFF;
        attrs[attr_count].param[0] = serial_status->fade_off;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    /* 风扇属性 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FAN_SPEED;
        attrs[attr_count].param[0] = serial_status->fan_speed;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FAN_MODE;
        attrs[attr_count].param[0] = serial_status->fan_mode;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FAN_ROCK;
        attrs[attr_count].param[0] = serial_status->fan_rock;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_FAN_DIR;
        attrs[attr_count].param[0] = serial_status->fan_dir;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    /* 情景和灯光模式 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_SCENE_SWITCH;
        attrs[attr_count].param[0] = serial_status->scene_type;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_LIGHT_MODE;
        attrs[attr_count].param[0] = serial_status->light_mode;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    /* 功能模式 */
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_MUTE;
        attrs[attr_count].param[0] = serial_status->mute;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_ANTI_THEFT;
        attrs[attr_count].param[0] = serial_status->anti_theft;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    if (attr_count < max_attrs) {
        attrs[attr_count].attr_id = ATTR_DND;
        attrs[attr_count].param[0] = serial_status->dnd;
        attrs[attr_count].param_len = 1;
        attr_count++;
    }
    
    return attr_count;
}

/**
 * @brief 将串口属性列表转换为设备状态
 */
int bridge_serial_attrs_to_status(const serial_attribute_t *attrs,
                                  int attr_count,
                                  serial_device_status_t *serial_status) {
    if (!attrs || attr_count <= 0 || !serial_status) {
        return -1;
    }
    
    for (int i = 0; i < attr_count; i++) {
        const serial_attribute_t *attr = &attrs[i];
        
        switch (attr->attr_id) {
            case ATTR_LIGHT_TOTAL_SW:
                if (attr->param_len > 0) {
                    serial_status->light_total_sw = attr->param[0];
                }
                break;
                
            case ATTR_WHITE_LIGHT_SW:
                if (attr->param_len > 0) {
                    serial_status->white_light_sw = attr->param[0];
                }
                break;
                
            case ATTR_COLOR_LIGHT_SW:
                if (attr->param_len > 0) {
                    serial_status->color_light_sw = attr->param[0];
                }
                break;
                
            case ATTR_FAN_SW:
                if (attr->param_len > 0) {
                    serial_status->fan_sw = attr->param[0];
                }
                break;
                
            case ATTR_WHITE_LIGHT_CFG:
                if (attr->param_len >= 2) {
                    serial_status->white_br = attr->param[0];
                    serial_status->white_ct = attr->param[1];
                }
                break;
                
            case ATTR_COLOR_LIGHT_CFG:
                if (attr->param_len >= 4) {
                    serial_status->color_r = attr->param[0];
                    serial_status->color_g = attr->param[1];
                    serial_status->color_b = attr->param[2];
                    serial_status->color_br = attr->param[3];
                }
                break;
                
            case ATTR_FADE_ON:
                if (attr->param_len > 0) {
                    serial_status->fade_on = attr->param[0];
                }
                break;
                
            case ATTR_FADE_OFF:
                if (attr->param_len > 0) {
                    serial_status->fade_off = attr->param[0];
                }
                break;
                
            case ATTR_FAN_SPEED:
                if (attr->param_len > 0) {
                    serial_status->fan_speed = attr->param[0];
                }
                break;
                
            case ATTR_FAN_MODE:
                if (attr->param_len > 0) {
                    serial_status->fan_mode = attr->param[0];
                }
                break;
                
            case ATTR_FAN_ROCK:
                if (attr->param_len > 0) {
                    serial_status->fan_rock = attr->param[0];
                }
                break;
                
            case ATTR_FAN_DIR:
                if (attr->param_len > 0) {
                    serial_status->fan_dir = attr->param[0];
                }
                break;
                
            case ATTR_SCENE_SWITCH:
                if (attr->param_len > 0) {
                    serial_status->scene_type = attr->param[0];
                }
                break;
                
            case ATTR_LIGHT_MODE:
                if (attr->param_len > 0) {
                    serial_status->light_mode = attr->param[0];
                }
                break;
                
            case ATTR_MUTE:
                if (attr->param_len > 0) {
                    serial_status->mute = attr->param[0];
                }
                break;
                
            case ATTR_ANTI_THEFT:
                if (attr->param_len > 0) {
                    serial_status->anti_theft = attr->param[0];
                }
                break;
                
            case ATTR_DND:
                if (attr->param_len > 0) {
                    serial_status->dnd = attr->param[0];
                }
                break;

            case ATTR_LIGHT_COUNTDOWN_EN:
                if (attr->param_len > 0) {
                    serial_status->light_countdown_en = attr->param[0];
                }
                break;

            case ATTR_LIGHT_COUNTDOWN:
                if (attr->param_len >= 4) {
                    serial_status->light_countdown = ((uint32_t)attr->param[0] << 24) |
                                                      ((uint32_t)attr->param[1] << 16) |
                                                      ((uint32_t)attr->param[2] << 8)  |
                                                       (uint32_t)attr->param[3];
                }
                break;

            case ATTR_LIGHT_COUNTDOWN_LEFT:
                if (attr->param_len >= 4) {
                    serial_status->light_countdown_left = ((uint32_t)attr->param[0] << 24) |
                                                           ((uint32_t)attr->param[1] << 16) |
                                                           ((uint32_t)attr->param[2] << 8)  |
                                                            (uint32_t)attr->param[3];
                }
                break;

            case ATTR_FAN_COUNTDOWN_EN:
                if (attr->param_len > 0) {
                    serial_status->fan_countdown_en = attr->param[0];
                }
                break;

            case ATTR_FAN_COUNTDOWN:
                if (attr->param_len >= 4) {
                    serial_status->fan_countdown = ((uint32_t)attr->param[0] << 24) |
                                                    ((uint32_t)attr->param[1] << 16) |
                                                    ((uint32_t)attr->param[2] << 8)  |
                                                     (uint32_t)attr->param[3];
                }
                break;

            case ATTR_FAN_COUNTDOWN_LEFT:
                if (attr->param_len >= 4) {
                    serial_status->fan_countdown_left = ((uint32_t)attr->param[0] << 24) |
                                                         ((uint32_t)attr->param[1] << 16) |
                                                         ((uint32_t)attr->param[2] << 8)  |
                                                          (uint32_t)attr->param[3];
                }
                break;
                
            default:
                Log_i("Warning: Unknown attribute ID: 0x%02X\n", attr->attr_id);
                break;
        }
    }
    
    return 0;
}

/**
 * @brief 打印转换映射信息
 */
void bridge_print_mapping_info(void) {
    Log_i("========== Protocol Bridge Mapping Info ==========\n");
    Log_i("\n[Design Principle]\n");
    Log_i("  1. JSON String -> device_status_t (json_parse_command)\n");
    Log_i("  2. device_status_t <-> serial_device_status_t (direct conversion)\n");
    Log_i("  3. serial_device_status_t -> serial_attribute_t (for serial frame)\n");
    Log_i("  4. serial_attribute_t -> serial_device_status_t (parse received)\n");
    Log_i("  5. serial_device_status_t -> device_status_t (bridge_serial_status_to_json_status)\n");
    Log_i("  6. device_status_t -> JSON String (json_generate_status)\n");
    
    Log_i("\n[Advantages]\n");
    Log_i("  - Parse JSON only once\n");
    Log_i("  - Direct struct-to-struct conversion\n");
    Log_i("  - No redundant parsing/generation\n");
    Log_i("  - Clear and efficient workflow\n");
    
    Log_i("\n[API Functions]\n");
    Log_i("  Core:\n");
    Log_i("    - bridge_json_status_to_serial_status()\n");
    Log_i("    - bridge_serial_status_to_json_status()\n");
    Log_i("  Complete Flow:\n");
    Log_i("    - bridge_json_to_serial_frame()\n");
    Log_i("    - bridge_serial_attrs_to_json_string()\n");
    Log_i("    - bridge_serial_frame_to_json_string()\n");
    
    Log_i("\n===============================================\n");
}

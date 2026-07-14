/**
 * @file colink_uart_proto.c
 * @brief 恒申五路六档风扇灯串口通讯协议实现
 */

#include "colink_uart_proto.h"
#include "usr_ctrl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ========== 静态辅助函数 ========== */
static uint8_t serial_get_attr_param_len(uint8_t attr_id);

/**
 * @brief 将16位整数转换为大端字节序
 */
static void uint16_to_big_endian(uint16_t val, uint8_t *bytes) {
    bytes[0] = (val >> 8) & 0xFF;
    bytes[1] = val & 0xFF;
}

/**
 * @brief 从大端字节序转换16位整数
 */
static uint16_t big_endian_to_uint16(const uint8_t *bytes) {
    return ((uint16_t)bytes[0] << 8) | bytes[1];
}

/**
 * @brief 将32位整数转换为大端字节序
 */
static void uint32_to_big_endian(uint32_t val, uint8_t *bytes) {
    bytes[0] = (val >> 24) & 0xFF;
    bytes[1] = (val >> 16) & 0xFF;
    bytes[2] = (val >> 8) & 0xFF;
    bytes[3] = val & 0xFF;
}

/* ========== 主要API函数实现 ========== */

/**
 * @brief 初始化串口帧
 */
void serial_init_frame(serial_frame_t *frame) {
    if (frame == NULL) {
        return;
    }
    memset(frame, 0, sizeof(serial_frame_t));
    frame->header = SERIAL_FRAME_HEADER;
}

/**
 * @brief 计算校验和
 */
uint8_t serial_calc_checksum(const uint8_t *data, uint8_t len) {
    uint32_t sum = 0;
    for (uint8_t i = 0; i < len; i++) {
        sum += data[i];
    }
    return (uint8_t)(sum % 256);
}

/**
 * @brief 构建串口帧
 */
int serial_build_frame(serial_frame_t *frame) {
    if (frame == NULL) {
        return -1;
    }
    
    // 计算帧长度（包含长度字节本身）
    uint8_t len = 1;  // 长度字节本身
    len += 1 + 1;     // opcode + tseq
    for (uint8_t i = 0; i < frame->attr_count; i++) {
        len += 1 + frame->attrs[i].param_len;  // attr_id + param
    }
    len += 1;  // checksum
    
    frame->length = len;
    
    // 构建帧数据
    uint8_t *p = frame->frame_data;
    
    // 帧头（大端）
    uint16_to_big_endian(frame->header, p);
    p += 2;
    
    // 长度
    *p++ = frame->length;
    
    // Opcode
    *p++ = frame->opcode;
    
    // TSEQ
    *p++ = frame->tseq;
    
    // 属性
    for (uint8_t i = 0; i < frame->attr_count; i++) {
        *p++ = frame->attrs[i].attr_id;
        memcpy(p, frame->attrs[i].param, frame->attrs[i].param_len);
        p += frame->attrs[i].param_len;
    }
    
    // 计算校验和
    frame->checksum = serial_calc_checksum(&frame->length, len - 1);
    *p++ = frame->checksum;
    
    frame->frame_len = p - frame->frame_data;
    
    return 0;
}

/**
 * @brief 解析串口帧
 */
int serial_parse_frame(const uint8_t *data, uint8_t data_len, serial_frame_t *frame) {
    if (data == NULL || frame == NULL || data_len < 4) {
        return -1;
    }
    
    // 检查帧头
    uint16_t header = big_endian_to_uint16(data);
    if (header != SERIAL_FRAME_HEADER) {
        Log_i("Invalid frame header: 0x%04X\n", header);
        return -1;
    }
    
    // 解析长度（len 已包含自身，仅需减帧头2字节）
    uint8_t length = data[2];
    if (length > data_len - 2) {  // 总帧长 = 帧头(2) + 长度字节(包含自身)
        Log_i("Frame length mismatch\n");
        return -1;
    }
    
    // 验证校验和
    uint8_t checksum = serial_calc_checksum(&data[2], length - 1);
    if (checksum != data[2 + length - 1]) {
        Log_i("Checksum error: calc=0x%02X, recv=0x%02X\n", checksum, data[2 + length - 1]);
        return -1;
    }
    
    // 填充帧结构
    frame->header = header;
    frame->length = length;
    frame->opcode = data[3];
    frame->tseq = data[4];
    
    // 解析属性
    uint8_t *p = (uint8_t*)&data[5];
    uint8_t parsed_len = 3;  // 长度(1) + opcode(1) + tseq(1) = 3
    frame->attr_count = 0;
    
    while (parsed_len < length - 1 && frame->attr_count < SERIAL_MAX_ATTRIBUTES) {
        serial_attribute_t *attr = &frame->attrs[frame->attr_count];
        attr->attr_id = *p++;
        parsed_len++;
        
        // 根据Attribute ID确定参数长度
        attr->param_len = serial_get_attr_param_len(attr->attr_id);
        if (attr->param_len > 0 && parsed_len + attr->param_len <= length - 1) {
            memcpy(attr->param, p, attr->param_len);
            p += attr->param_len;
            parsed_len += attr->param_len;
        }
        
        frame->attr_count++;
    }
    
    frame->checksum = data[2 + length - 1];
    memcpy(frame->frame_data, data, 2 + length);
    frame->frame_len = 2 + length;
    
    return 0;
}

/**
 * @brief 获取属性参数长度
 */
static uint8_t serial_get_attr_param_len(uint8_t attr_id) {
    switch (attr_id) {
        /* ---- 通用属性 ---- */
        case ATTR_ERROR_CODE:    return 2;  // target_attr_id(1) + error_code(1)
        case ATTR_FIRMWARE_VER:  return 4;  // uint32 version_number
        case ATTR_NETWORK_STATE: return 1;  // uint8 network_state
        case ATTR_SERIAL_FRAME:  return 0;  // NULL, 无参数
        case ATTR_DELETE_DEVICE: return 0;  // NULL, 无参数
        case ATTR_DATA_SOURCE:   return 1;  // uint8 data_source
        case ATTR_PROTOCOL_VER:  return 1;  // uint8 version
        case ATTR_HEARTBEAT:     return 1;  // uint8 heart_beat
        case ATTR_PAIR_NETWORK:  return 3;  // uint8*3 (pair_act + pair_type + pair_result)
        case ATTR_TIME_INFO:     return 8;  // uint8*2 + uint32 + int16

        /* ---- 可选功能清单 ---- */
        case ATTR_OPT_FEATURE:   return 4;  // uint32 opt_feature_map

        /* ---- 灯/风扇控制 - 1字节属性 ---- */
        case ATTR_LIGHT_TOTAL_SW:
        case ATTR_WHITE_LIGHT_SW:
        case ATTR_COLOR_LIGHT_SW:
        case ATTR_FAN_SW:
        case ATTR_FAN_ROCK:
        case ATTR_FAN_DIR:
        case ATTR_MUTE:
        case ATTR_ANTI_THEFT:
        case ATTR_DND:
        case ATTR_LIGHT_COUNTDOWN_EN:
        case ATTR_FAN_COUNTDOWN_EN:
        case ATTR_LIGHT_MODE:          // uint8 lType
        case ATTR_TOTAL_SW:            // uint8 onoff
            return 1;

        /* ---- 灯/风扇配置 - 多字节属性 ---- */
        case ATTR_WHITE_LIGHT_CFG: return 2;  // br(1) + ct(1)
        case ATTR_COLOR_LIGHT_CFG: return 4;  // R + G + B + ColorBr

        /* ---- 灯/风扇控制 - 1字节 ---- */
        case ATTR_FADE_ON:
        case ATTR_FADE_OFF:
        case ATTR_FAN_SPEED:
        case ATTR_FAN_MODE:
        case ATTR_SCENE_SWITCH:
        case ATTR_CT_STEP:             // uint8 ctStep
        case ATTR_BR_STEP:             // uint8 brStep
            return 1;

        /* ---- 上电状态 ---- */
        case ATTR_FAN_STARTUP:   return 4;   // startup + mode + speed + switch
        case ATTR_LIGHT_STARTUP: return 10;   // 变长, 最大10字节

        /* ---- 延时关闭(弃用) ---- */
        case ATTR_DELAY_OFF:     return 4;   // uint32 delay_s

        /* ---- 能力集 ---- */
        case ATTR_CAP_TOTAL:     return 4;   // uint8*4 (totalControl+mute+antiTheft+dnd)
        case ATTR_CAP_LIGHT:     return 13;  // uint8*5 + uint16*4
        case ATTR_CAP_WHITE:     return 7;   // uint8*3 + uint16*2
        case ATTR_CAP_COLOR:     return 3;   // uint8*3 (onoff+bright+setColor)
        case ATTR_CAP_FAN:       return 12;  // uint8*8 + uint16*2

        /* ---- 倒计时 ---- */
        case ATTR_LIGHT_COUNTDOWN:
        case ATTR_FAN_COUNTDOWN:
            return 4;  // uint32, 单位: 分钟
        case ATTR_LIGHT_COUNTDOWN_LEFT:
        case ATTR_FAN_COUNTDOWN_LEFT:
            return 4;  // uint32, 单位: 秒

        /* ---- 变长属性 ---- */
        case ATTR_SCENE_CONFIG:
            return 0;  // 变长(固定头5字节 + 变长RGB列表), 需要特殊处理

        default:
            return 0;  // 需要特殊处理
    }
}

/**
 * @brief 添加属性到帧
 */
int serial_add_attribute(serial_frame_t *frame, uint8_t attr_id,
                         const uint8_t *param, uint8_t param_len) {
    if (frame == NULL || frame->attr_count >= SERIAL_MAX_ATTRIBUTES) {
        return -1;
    }
    
    serial_attribute_t *attr = &frame->attrs[frame->attr_count];
    attr->attr_id = attr_id;
    attr->param_len = param_len;
    
    if (param != NULL && param_len > 0) {
        memcpy(attr->param, param, param_len);
    }
    
    frame->attr_count++;
    return 0;
}

/**
 * @brief 创建设置请求帧（WIFI->MCU）
 */
int serial_create_set_req(serial_frame_t *frame, uint8_t tseq,
                          const serial_attribute_t *attrs, uint8_t attr_count) {
    if (frame == NULL || attrs == NULL || attr_count == 0) {
        return -1;
    }
    
    serial_init_frame(frame);
    frame->opcode = OPCODE_SET_REQ;
    frame->tseq = tseq;
    
    for (uint8_t i = 0; i < attr_count; i++) {
        serial_add_attribute(frame, attrs[i].attr_id, attrs[i].param, attrs[i].param_len);
    }
    
    return serial_build_frame(frame);
}

/**
 * @brief 创建设置应答帧（MCU->WIFI）
 */
int serial_create_set_rsp(serial_frame_t *frame, uint8_t tseq, uint8_t error_code) {
    if (frame == NULL) {
        return -1;
    }
    
    serial_init_frame(frame);
    frame->opcode = OPCODE_SET_RSP;
    frame->tseq = tseq;
    
    if (error_code != ERR_SUCCESS) {
        uint8_t param[2] = {0x00, error_code};  // ATTR_ERROR_CODE
        serial_add_attribute(frame, ATTR_ERROR_CODE, param, 2);
    }
    
    return serial_build_frame(frame);
}

/**
 * @brief 创建上报请求帧（MCU->WIFI）
 */
int serial_create_ind_req(serial_frame_t *frame, uint8_t tseq,
                          const serial_attribute_t *attrs, uint8_t attr_count) {
    if (frame == NULL || attrs == NULL || attr_count == 0) {
        return -1;
    }
    
    serial_init_frame(frame);
    frame->opcode = OPCODE_IND_REQ;
    frame->tseq = tseq;
    
    for (uint8_t i = 0; i < attr_count; i++) {
        serial_add_attribute(frame, attrs[i].attr_id, attrs[i].param, attrs[i].param_len);
    }
    
    return serial_build_frame(frame);
}

/**
 * @brief 创建上报确认帧（WIFI->MCU）
 */
int serial_create_ind_cfm(serial_frame_t *frame, uint8_t tseq, uint8_t error_code) {
    if (frame == NULL) {
        return -1;
    }
    
    serial_init_frame(frame);
    frame->opcode = OPCODE_IND_CFM;
    frame->tseq = tseq;
    
    if (error_code != ERR_SUCCESS) {
        uint8_t param[2] = {0x00, error_code};
        serial_add_attribute(frame, ATTR_ERROR_CODE, param, 2);
    }
    
    return serial_build_frame(frame);
}

/**
 * @brief 打印帧内容
 */
void serial_print_frame(const serial_frame_t *frame) {
    if (frame == NULL) {
        return;
    }
    
    Log_i("=== Serial Frame ===\n");
    Log_i("Header: 0x%04X\n", frame->header);
    Log_i("Length: %d\n", frame->length);
    Log_i("Opcode: 0x%02X\n", frame->opcode);
    Log_i("TSEQ: %d\n", frame->tseq);
    Log_i("Attr Count: %d\n", frame->attr_count);
    
    for (uint8_t i = 0; i < frame->attr_count; i++) {
        Log_i("  Attr[%d]: ID=0x%02X, Len=%d, Data=", 
               i, frame->attrs[i].attr_id, frame->attrs[i].param_len);
        for (uint8_t j = 0; j < frame->attrs[i].param_len; j++) {
            Log_i("%02X ", frame->attrs[i].param[j]);
        }
        Log_i("\n");
    }
    
    Log_i("Checksum: 0x%02X\n", frame->checksum);
    Log_i("Frame Data: ");
    for (uint8_t i = 0; i < frame->frame_len; i++) {
        Log_i("%02X ", frame->frame_data[i]);
    }
    Log_i("\n");
}

/**
 * @brief 初始化设备状态
 */
void serial_init_status(serial_device_status_t *status) {
    if (status == NULL) {
        return;
    }
    
    memset(status, 0, sizeof(serial_device_status_t));
    
    status->light_total_sw = 0;
    status->white_light_sw = 0;
    status->color_light_sw = 0;
    status->fan_sw = 0;
    
    status->white_br = 50;
    status->white_ct = 50;
    
    status->color_r = 255;
    status->color_g = 255;
    status->color_b = 255;
    status->color_br = 50;
    
    status->fade_on = 0;
    status->fade_off = 0;
    
    status->fan_speed = 1;
    status->fan_mode = FAN_MODE_MANUAL_SERIAL;
    status->fan_rock = 0;
    status->fan_dir = FAN_DIR_FORWARD_SERIAL;
    
    status->scene_type = SCENE_BRIGHT_SERIAL;
    status->light_mode = LIGHT_MODE_WHITE_SERIAL;
    
    status->light_countdown_en = 0;
    status->light_countdown = 0;
    status->light_countdown_left = 0;
    status->fan_countdown_en = 0;
    status->fan_countdown = 0;
    status->fan_countdown_left = 0;
    
    status->mute = 0;
    status->anti_theft = 0;
    status->dnd = 0;
}

/**
 * @brief 解析属性到设备状态
 */
int serial_parse_attrs_to_status(const serial_attribute_t *attrs, uint8_t attr_count,
                                  serial_device_status_t *status) {
    if (attrs == NULL || status == NULL || attr_count == 0) {
        return -1;
    }
    
    for (uint8_t i = 0; i < attr_count; i++) {
        const serial_attribute_t *attr = &attrs[i];
        
        switch (attr->attr_id) {
            case ATTR_LIGHT_TOTAL_SW:
                if (attr->param_len >= 1) status->light_total_sw = attr->param[0];
                break;
            case ATTR_WHITE_LIGHT_SW:
                if (attr->param_len >= 1) status->white_light_sw = attr->param[0];
                break;
            case ATTR_COLOR_LIGHT_SW:
                if (attr->param_len >= 1) status->color_light_sw = attr->param[0];
                break;
            case ATTR_FAN_SW:
                if (attr->param_len >= 1) status->fan_sw = attr->param[0];
                break;
            case ATTR_WHITE_LIGHT_CFG:
                if (attr->param_len >= 2) {
                    status->white_br = attr->param[0];
                    status->white_ct = attr->param[1];
                }
                break;
            case ATTR_COLOR_LIGHT_CFG:
                if (attr->param_len >= 4) {
                    status->color_r = attr->param[0];
                    status->color_g = attr->param[1];
                    status->color_b = attr->param[2];
                    status->color_br = attr->param[3];
                }
                break;
            case ATTR_FADE_ON:
                if (attr->param_len >= 1) status->fade_on = attr->param[0];
                break;
            case ATTR_FADE_OFF:
                if (attr->param_len >= 1) status->fade_off = attr->param[0];
                break;
            case ATTR_FAN_SPEED:
                if (attr->param_len >= 1) status->fan_speed = attr->param[0];
                break;
            case ATTR_FAN_MODE:
                if (attr->param_len >= 1) status->fan_mode = attr->param[0];
                break;
            case ATTR_FAN_ROCK:
                if (attr->param_len >= 1) status->fan_rock = attr->param[0];
                break;
            case ATTR_FAN_DIR:
                if (attr->param_len >= 1) status->fan_dir = attr->param[0];
                break;
            case ATTR_SCENE_SWITCH:
                if (attr->param_len >= 1) status->scene_type = attr->param[0];
                break;
            case ATTR_LIGHT_MODE:
                if (attr->param_len >= 1) status->light_mode = attr->param[0];
                break;
            case ATTR_MUTE:
                if (attr->param_len >= 1) status->mute = attr->param[0];
                break;
            case ATTR_ANTI_THEFT:
                if (attr->param_len >= 1) status->anti_theft = attr->param[0];
                break;
            case ATTR_DND:
                if (attr->param_len >= 1) status->dnd = attr->param[0];
                break;
            case ATTR_LIGHT_COUNTDOWN_EN:
                if (attr->param_len >= 1) status->light_countdown_en = attr->param[0];
                break;
            case ATTR_LIGHT_COUNTDOWN:
                // uint32 大端, 单位: 分钟
                if (attr->param_len >= 4) {
                    status->light_countdown = ((uint32_t)attr->param[0] << 24) |
                                               ((uint32_t)attr->param[1] << 16) |
                                               ((uint32_t)attr->param[2] << 8)  |
                                                (uint32_t)attr->param[3];
                }
                break;
            case ATTR_LIGHT_COUNTDOWN_LEFT:
                // uint32 大端, 单位: 秒
                if (attr->param_len >= 4) {
                    status->light_countdown_left = ((uint32_t)attr->param[0] << 24) |
                                                    ((uint32_t)attr->param[1] << 16) |
                                                    ((uint32_t)attr->param[2] << 8)  |
                                                     (uint32_t)attr->param[3];
                }
                break;
            case ATTR_FAN_COUNTDOWN_EN:
                if (attr->param_len >= 1) status->fan_countdown_en = attr->param[0];
                break;
            case ATTR_FAN_COUNTDOWN:
                // uint32 大端, 单位: 分钟
                if (attr->param_len >= 4) {
                    status->fan_countdown = ((uint32_t)attr->param[0] << 24) |
                                             ((uint32_t)attr->param[1] << 16) |
                                             ((uint32_t)attr->param[2] << 8)  |
                                              (uint32_t)attr->param[3];
                }
                break;
            case ATTR_FAN_COUNTDOWN_LEFT:
                // uint32 大端, 单位: 秒
                if (attr->param_len >= 4) {
                    status->fan_countdown_left = ((uint32_t)attr->param[0] << 24) |
                                                  ((uint32_t)attr->param[1] << 16) |
                                                  ((uint32_t)attr->param[2] << 8)  |
                                                   (uint32_t)attr->param[3];
                }
                break;
            default:
                Log_i("Unknown attribute ID: 0x%02X\n", attr->attr_id);
                break;
        }
    }
    
    return 0;
}

/**
 * @brief 将设备状态转换为属性
 */
int serial_status_to_attrs(const serial_device_status_t *status, serial_attribute_t *attrs) {
    if (status == NULL || attrs == NULL) {
        return 0;
    }
    
    int count = 0;
    
    // 灯总开关
    attrs[count].attr_id = ATTR_LIGHT_TOTAL_SW;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->light_total_sw;
    count++;
    
    // 白光灯开关
    attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->white_light_sw;
    count++;
    
    // 彩光灯开关
    attrs[count].attr_id = ATTR_COLOR_LIGHT_SW;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->color_light_sw;
    count++;
    
    // 风扇开关
    attrs[count].attr_id = ATTR_FAN_SW;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->fan_sw;
    count++;
    
    // 白光配置
    attrs[count].attr_id = ATTR_WHITE_LIGHT_CFG;
    attrs[count].param_len = 2;
    attrs[count].param[0] = status->white_br;
    attrs[count].param[1] = status->white_ct;
    count++;
    
    // 彩光配置
    attrs[count].attr_id = ATTR_COLOR_LIGHT_CFG;
    attrs[count].param_len = 4;
    attrs[count].param[0] = status->color_r;
    attrs[count].param[1] = status->color_g;
    attrs[count].param[2] = status->color_b;
    attrs[count].param[3] = status->color_br;
    count++;
    
    // 风扇状态
    attrs[count].attr_id = ATTR_FAN_SPEED;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->fan_speed;
    count++;
    
    attrs[count].attr_id = ATTR_FAN_MODE;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->fan_mode;
    count++;
    
    attrs[count].attr_id = ATTR_FAN_ROCK;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->fan_rock;
    count++;
    
    attrs[count].attr_id = ATTR_FAN_DIR;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->fan_dir;
    count++;

    // 灯倒计时
    attrs[count].attr_id = ATTR_LIGHT_COUNTDOWN_EN;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->light_countdown_en;
    count++;

    if (status->light_countdown_en) {
        attrs[count].attr_id = ATTR_LIGHT_COUNTDOWN;
        attrs[count].param_len = 4;
        uint32_to_big_endian(status->light_countdown, attrs[count].param);
        count++;
    }

    // 风扇倒计时
    attrs[count].attr_id = ATTR_FAN_COUNTDOWN_EN;
    attrs[count].param_len = 1;
    attrs[count].param[0] = status->fan_countdown_en;
    count++;

    if (status->fan_countdown_en) {
        attrs[count].attr_id = ATTR_FAN_COUNTDOWN;
        attrs[count].param_len = 4;
        uint32_to_big_endian(status->fan_countdown, attrs[count].param);
        count++;
    }

    return count;
}

/* ========== 示例函数 ========== */

/**
 * @brief 创建开灯命令
 */
int serial_create_light_on_cmd(serial_frame_t *frame, uint8_t tseq) {
    serial_attribute_t attr;
    attr.attr_id = ATTR_LIGHT_TOTAL_SW;
    attr.param_len = 1;
    attr.param[0] = 1;  // 打开
    
    return serial_create_set_req(frame, tseq, &attr, 1);
}

/**
 * @brief 创建关灯命令
 */
int serial_create_light_off_cmd(serial_frame_t *frame, uint8_t tseq) {
    serial_attribute_t attrs[3];
    
    // 灯总开关
    attrs[0].attr_id = ATTR_LIGHT_TOTAL_SW;
    attrs[0].param_len = 1;
    attrs[0].param[0] = 0;  // 关闭
    
    // 白光开关
    attrs[1].attr_id = ATTR_WHITE_LIGHT_SW;
    attrs[1].param_len = 1;
    attrs[1].param[0] = 0;
    
    // 彩光开关
    attrs[2].attr_id = ATTR_COLOR_LIGHT_SW;
    attrs[2].param_len = 1;
    attrs[2].param[0] = 0;
    
    return serial_create_set_req(frame, tseq, attrs, 3);
}

/**
 * @brief 创建设置白光命令
 */
int serial_create_white_light_cmd(serial_frame_t *frame, uint8_t tseq, 
                                   uint8_t onoff, uint8_t br, uint8_t ct) {
    serial_attribute_t attrs[3];
    int attr_count = 0;
    
    // 灯工作模式
    attrs[attr_count].attr_id = ATTR_LIGHT_MODE;
    attrs[attr_count].param_len = 1;
    attrs[attr_count].param[0] = LIGHT_MODE_WHITE_SERIAL;
    attr_count++;
    
    // 白光灯开关
    attrs[attr_count].attr_id = ATTR_WHITE_LIGHT_SW;
    attrs[attr_count].param_len = 1;
    attrs[attr_count].param[0] = onoff;
    attr_count++;
    
    // 白光配置
    if (onoff == 1) {
        attrs[attr_count].attr_id = ATTR_WHITE_LIGHT_CFG;
        attrs[attr_count].param_len = 2;
        attrs[attr_count].param[0] = br;
        attrs[attr_count].param[1] = ct;
        attr_count++;
    }
    
    return serial_create_set_req(frame, tseq, attrs, attr_count);
}

/**
 * @brief 创建风扇控制命令
 */
int serial_create_fan_cmd(serial_frame_t *frame, uint8_t tseq, uint8_t onoff,
                          uint8_t mode, uint8_t speed) {
    serial_attribute_t attrs[3];
    int attr_count = 0;
    
    // 风扇开关
    attrs[attr_count].attr_id = ATTR_FAN_SW;
    attrs[attr_count].param_len = 1;
    attrs[attr_count].param[0] = onoff;
    attr_count++;
    
    // 风扇模式
    if (onoff == 1 && mode <= 3) {
        attrs[attr_count].attr_id = ATTR_FAN_MODE;
        attrs[attr_count].param_len = 1;
        attrs[attr_count].param[0] = mode;
        attr_count++;
    }
    
    // 风速
    if (onoff == 1 && mode == FAN_MODE_MANUAL_SERIAL && speed >= 1 && speed <= 100) {
        attrs[attr_count].attr_id = ATTR_FAN_SPEED;
        attrs[attr_count].param_len = 1;
        attrs[attr_count].param[0] = speed;
        attr_count++;
    }
    
    return serial_create_set_req(frame, tseq, attrs, attr_count);
}

/**
 * @brief 创建设备状态上报帧
 */
int serial_create_status_report(serial_frame_t *frame, uint8_t tseq,
                                 const serial_device_status_t *status) {
    serial_attribute_t attrs[16];
    int attr_count = serial_status_to_attrs(status, attrs);
    
    return serial_create_ind_req(frame, tseq, attrs, attr_count);
}

/**
 * @brief 打印设备状态
 */
void serial_print_status(const serial_device_status_t *status) {
    if (status == NULL) {
        return;
    }
    
    Log_i("=== Device Status (Serial) ===\n");
    Log_i("Light: total_sw=%d, white_sw=%d, color_sw=%d\n",
           status->light_total_sw, status->white_light_sw, status->color_light_sw);
    Log_i("White Light: br=%d, ct=%d\n", status->white_br, status->white_ct);
    Log_i("Color Light: R=%d, G=%d, B=%d, br=%d\n",
           status->color_r, status->color_g, status->color_b, status->color_br);
    Log_i("Fan: sw=%d, speed=%d, mode=%d, rock=%d, dir=%d\n",
           status->fan_sw, status->fan_speed, status->fan_mode,
           status->fan_rock, status->fan_dir);
    Log_i("Scene: type=%d, light_mode=%d\n", status->scene_type, status->light_mode);
    Log_i("Countdown: light_en=%d, light=%lu min, light_left=%lu sec\n",
           status->light_countdown_en, (unsigned long)status->light_countdown, 
           (unsigned long)status->light_countdown_left);
    Log_i("Countdown: fan_en=%d, fan=%lu min, fan_left=%lu sec\n",
           status->fan_countdown_en, (unsigned long)status->fan_countdown,
           (unsigned long)status->fan_countdown_left);
    Log_i("Mode: mute=%d, anti_theft=%d, dnd=%d\n",
           status->mute, status->anti_theft, status->dnd);
}

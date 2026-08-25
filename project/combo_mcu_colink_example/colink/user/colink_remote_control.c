/**
 * @file colink_remote_control.c
 * @brief 风扇灯BLE遥控器控制流程实现
 *
 * 数据链路:
 *   BLE扫描回调(usr_ble_app.c) -> COLINK_REMOTE_MSG_SCAN_RPT消息
 *   -> coolkitLightSmartCmdParse(静态库) -> colink_remote_cmd_parse_cbk(ColinkRemote任务)
 *   -> 遥控指令转为属性经UART下发MCU(数据源=遥控器, 不改本地状态/不上报云端)
 *   -> MCU执行后 IND_REQ 回显最新状态
 *   -> colink_uart_attrs_to_cloud(串口接收路径) 更新本地状态并上报云端同步APP
 *
 * 学习/绑定: 按 addr+group 记录遥控器, 持久化到KV
 * 配对窗口: 上电自动进入配对模式(10s), 期间收到任意有效遥控数据即绑定;
 *           正常学习模式(遥控0x13/消息触发)窗口30s
 */

#include "coolkit_light_smart.h"
#include "colink_remote_control.h"
#include "colink_net_proto.h"
#include "colink_uart_driver.h"
#include "colink_mcu_driver_port.h"
#include "colink_define.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"
#include "ln_misc.h"
#include "ln_utils.h"
#include "ln_kv_api.h"
#include "usr_ctrl.h"

#include <string.h>

/* ========== 遥控器协议命令定义 (静态库使用说明文档 第5节) ========== */

#define REMOTE_CMD_SWITCH       0x11    /* 开关灯/风扇 */
#define REMOTE_CMD_DIM          0x12    /* 调光(0x92同) */
#define REMOTE_CMD_STUDY        0x13    /* 学习/清码 */
#define REMOTE_CMD_FAN_SPEED    0x15    /* 调节风扇档位 */
#define REMOTE_CMD_FAN_MODE     0x42    /* 风模式设置 */
#define REMOTE_CMD_FAN_DIR      0x43    /* 风扇正反转设置 */
#define REMOTE_CMD_FAN_ROCK     0x44    /* 摇头控制 */

/* 0x11 Byte5 动作 */
#define REMOTE_ACT_OFF          0x00
#define REMOTE_ACT_ON           0x01
#define REMOTE_ACT_TOGGLE       0x02
#define REMOTE_ACT_CANCEL_DELAY 0x10    /* 取消延时 */

/* 0x11 Byte4 目标 */
#define REMOTE_TARGET_FAN       0x00
#define REMOTE_TARGET_LIGHT     0x01
#define REMOTE_TARGET_FAN_LIGHT 0x02
#define REMOTE_TARGET_BUZZER    0x03

/* 0x12 Byte5 调光类型 */
#define REMOTE_DIM_BR           0x00    /* 设置亮度 */
#define REMOTE_DIM_CT           0x01    /* 设置色温 */
#define REMOTE_DIM_BR_CT        0x02    /* 设置亮度+色温 */
#define REMOTE_DIM_BR_STEP_ADD  0x05    /* 亮度步进+ */
#define REMOTE_DIM_BR_STEP_SUB  0x06    /* 亮度步进- */
#define REMOTE_DIM_CT_STEP_ADD  0x07    /* 色温步进+ */
#define REMOTE_DIM_CT_STEP_SUB  0x08    /* 色温步进- */
#define REMOTE_DIM_BR_LONG_ADD  0x85    /* 长按亮度步进+ */
#define REMOTE_DIM_BR_LONG_SUB  0x86    /* 长按亮度步进- */
#define REMOTE_DIM_CT_LONG_ADD  0x87    /* 长按色温步进+ */
#define REMOTE_DIM_CT_LONG_SUB  0x88    /* 长按色温步进- */

/* 0x13 Byte5 学习动作 */
#define REMOTE_STUDY_EXIT       0x00    /* 退出学习模式 */
#define REMOTE_STUDY_ENTER      0x01    /* 进入学习模式 */
#define REMOTE_STUDY_CLEAR_ALL  0x02    /* 清除所有遥控器 */
#define REMOTE_STUDY_PAIR       0x03    /* 对码(学习/绑定) */
#define REMOTE_STUDY_CLEAR_CUR  0x04    /* 清除当前遥控器 */
#define REMOTE_STUDY_PAIR_NET   0x05    /* 进入蓝牙配网 */

/* 0x15 风扇档位 */
#define REMOTE_SPEED_STEP_ADD   0x80
#define REMOTE_SPEED_STEP_SUB   0x81

#define REMOTE_STUDY_TIMEOUT_MS      (30*1000)  /* 学习模式超时 */
#define REMOTE_STUDY_BOOT_TIMEOUT_MS (10*1000)  /* 上电自动配对窗口超时 */
#define REMOTE_DIM_STEP_DEFAULT     10         /* 步进缺省量(Byte4=0x00时) */
#define REMOTE_COUNTDOWN_MAX_MIN    1440       /* 倒计时上限(分钟) */

typedef struct
{
    uint16_t  id;
    uint16_t  len;
    void     *msg;
} colink_remote_msg_t;


COLINK_REMOTE_DRIVER_ADAPTER s_colinkRemoteDrvAdapter = {0};

static void colink_remote_light_ind(uint8_t en);
static void colink_remote_study_enter(uint32_t timeout_ms);


COLINK_REMOTE_DRIVER_ADAPTER *colink_remote_get_info(void)
{
    return &s_colinkRemoteDrvAdapter;
}

/* ========== 绑定列表管理 ========== */

static void colink_remote_kv_save(void)
{
    ln_kv_set((const char *)DEVICE_COLINK_REMOTE_CTL, (void *)s_colinkRemoteDrvAdapter.remote,
              sizeof(remote_dev_t) * COLINK_REMOTE_DEV_MAX);
}

static int colink_remote_find(uint32_t addr, uint8_t group)
{
    for (int i = 0; i < COLINK_REMOTE_DEV_MAX; i++) {
        if (s_colinkRemoteDrvAdapter.remote[i].en
                && s_colinkRemoteDrvAdapter.remote[i].addr == addr
                && s_colinkRemoteDrvAdapter.remote[i].group == group)
            return i;
    }
    return -1;
}

static uint8_t colink_remote_is_bound(uint32_t addr, uint8_t group)
{
    return (colink_remote_find(addr, group) >= 0);
}

static void colink_remote_bind(uint32_t addr, uint8_t group)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

    if (colink_remote_find(addr, group) >= 0)
        return;

    if (p->remote_dev_num < COLINK_REMOTE_DEV_MAX) {
        p->remote[p->remote_dev_num].en    = 1;
        p->remote[p->remote_dev_num].group = group;
        p->remote[p->remote_dev_num].addr  = addr;
        p->remote_dev_num++;
    } else {
        /* 已满(最多5个): 新遥控器覆盖最早绑定的(index 0), 其余依次前移 */
        Log_i("remote list full, replace oldest 0x%08x", p->remote[0].addr);
        memmove(&p->remote[0], &p->remote[1], sizeof(remote_dev_t) * (COLINK_REMOTE_DEV_MAX - 1));
        p->remote[COLINK_REMOTE_DEV_MAX-1].en    = 1;
        p->remote[COLINK_REMOTE_DEV_MAX-1].group = group;
        p->remote[COLINK_REMOTE_DEV_MAX-1].addr  = addr;
    }
    Log_i("bind remote addr 0x%08x group %d, total %d", addr, group, p->remote_dev_num);

    colink_remote_kv_save();

    /* 配对成功: 发送ATTR_SERIAL_FRAME(0x05无参标记)通知MCU, MCU可蜂鸣/闪灯提示 */
    {
        serial_attribute_t attrs[1];
        attrs[0].attr_id = ATTR_SERIAL_FRAME;
        attrs[0].param_len = 0;
        colink_uart_send_set_attrs(attrs, 1, COLINK_CMD_SRC_REM_CTL);
    }
}

static void colink_remote_unbind(uint32_t addr)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

    for (int i = 0; i < COLINK_REMOTE_DEV_MAX; i++) {
        if (p->remote[i].en && p->remote[i].addr == addr) {
            memmove(&p->remote[i], &p->remote[i+1],
                    sizeof(remote_dev_t) * (COLINK_REMOTE_DEV_MAX - 1 - i));
            memset(&p->remote[COLINK_REMOTE_DEV_MAX-1], 0, sizeof(remote_dev_t));
            if (p->remote_dev_num > 0)
                p->remote_dev_num--;
            i--;    /* memmove后当前槽位是待检查的新条目 */
        }
    }
    Log_i("unbind remote addr 0x%08x, total %d", addr, p->remote_dev_num);

    colink_remote_kv_save();
}

static void colink_remote_clear_all(void)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

    memset(p->remote, 0, sizeof(p->remote));
    p->remote_dev_num = 0;
    Log_i("clear all remote");

    colink_remote_kv_save();
}

/* ========== 属性下发: 遥控器变更 -> MCU ========== */

/**
 * @brief 遥控器控制仅下发属性到MCU(数据源=遥控器)
 *
 * 不修改本地状态、不直接上报云端; MCU执行后通过 IND_REQ 回显最新状态,
 * 由串口接收路径 colink_uart_attrs_to_cloud 完成本地状态更新与云端同步
 */
static void colink_remote_send_attrs(const serial_attribute_t *attrs, uint8_t attr_count)
{
    if (attrs == NULL || attr_count == 0)
        return;
    Log_i("[Remote] send %d attrs via UART", attr_count);
    colink_uart_send_set_attrs(attrs, attr_count, COLINK_CMD_SRC_REM_CTL);
}

static void colink_remote_u32_be(uint32_t val, uint8_t *bytes)
{
    bytes[0] = (val >> 24) & 0xFF;
    bytes[1] = (val >> 16) & 0xFF;
    bytes[2] = (val >> 8) & 0xFF;
    bytes[3] = val & 0xFF;
}

/* 目标选择 */
static uint8_t colink_remote_hit_light(uint8_t target)
{
    return (REMOTE_TARGET_LIGHT == target || REMOTE_TARGET_FAN_LIGHT == target);
}

static uint8_t colink_remote_hit_fan(uint8_t target)
{
    return (REMOTE_TARGET_FAN == target || REMOTE_TARGET_FAN_LIGHT == target);
}

/* 按动作计算目标值: 开1/关0/翻转(基于MCU最近回显的当前值取反) */
static uint8_t colink_remote_calc_act(uint8_t act, uint8_t cur)
{
    switch (act) {
        case REMOTE_ACT_ON:     return 1;
        case REMOTE_ACT_OFF:    return 0;
        case REMOTE_ACT_TOGGLE: return !cur;
        default:                return cur;
    }
}

/**
 * @brief 总开关指令按设备类型附加子灯开关属性
 *
 * 四类设备场景(依据能力集 model/relations):
 * 1.仅支持白光灯:              附加白光灯开关
 * 2.仅支持彩光灯:              附加彩光灯开关
 * 3.白彩互斥:                  开->按当前灯光类型择一打开; 关->白光彩光全关
 * 4.白彩可同时打开(relations含bit8): 开->白光彩光同时打开; 关->白光彩光全关
 */
static uint8_t colink_remote_build_sub_light_sw(uint8_t on, serial_attribute_t *attrs)
{
    device_capabilities_t *cap = &g_dev_cap;
    uint8_t has_white = (cap->light.model & LIGHT_CAP_WHITE) ? 1 : 0;
    uint8_t has_color = (cap->light.model & LIGHT_CAP_COLOR) ? 1 : 0;
    uint8_t coexist   = (cap->light.light_relations & LIGHT_CAP_WHITE_COLOR) ? 1 : 0;
    uint8_t count = 0;

    if (has_white && !has_color) {
        /* 仅白光灯设备 */
        attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = on;
        count++;
    } else if (!has_white && has_color) {
        /* 仅彩光灯设备 */
        attrs[count].attr_id = ATTR_COLOR_LIGHT_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = on;
        count++;
    } else if (has_white && has_color) {
        if (on) {
            if (coexist) {
                /* 白光彩光能同时打开: 同时打开 */
                attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
                attrs[count].param_len = 1;
                attrs[count].param[0] = 1;
                count++;
                attrs[count].attr_id = ATTR_COLOR_LIGHT_SW;
                attrs[count].param_len = 1;
                attrs[count].param[0] = 1;
                count++;
            } else {
                /* 白光彩光互斥: 按当前灯光类型择一打开, 默认白光 */
                if (L_TYPE_COLOR == g_device_sta.light.l_type) {
                    attrs[count].attr_id = ATTR_COLOR_LIGHT_SW;
                    attrs[count].param_len = 1;
                    attrs[count].param[0] = 1;
                    count++;
                } else {
                    attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
                    attrs[count].param_len = 1;
                    attrs[count].param[0] = 1;
                    count++;
                }
            }
        } else {
            /* 关: 白光彩光全关 */
            attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
            attrs[count].param_len = 1;
            attrs[count].param[0] = 0;
            count++;
            attrs[count].attr_id = ATTR_COLOR_LIGHT_SW;
            attrs[count].param_len = 1;
            attrs[count].param[0] = 0;
            count++;
        }
    }
    /* 能力集无白光/彩光: 仅下发总开关 */

    return count;
}

/* 开关动作(灯/风扇/蜂鸣器)转属性, 返回属性个数 */
static uint8_t colink_remote_build_switch_attrs(uint8_t act, uint8_t target, serial_attribute_t *attrs)
{
    uint8_t count = 0;

    if (colink_remote_hit_light(target)) {
        /* 总开关当前状态按协议逻辑关系推导: 白光灯/彩光灯任一为开即为开 */
        uint8_t on = colink_remote_calc_act(act,
                (g_device_sta.light.lw_switch || g_device_sta.light.lc_switch) ? 1 : 0);

        attrs[count].attr_id = ATTR_LIGHT_TOTAL_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = on;
        count++;

        /* 按设备能力场景附加子灯开关属性 */
        count += colink_remote_build_sub_light_sw(on, attrs + count);
    }
    if (colink_remote_hit_fan(target)) {
        attrs[count].attr_id = ATTR_FAN_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = colink_remote_calc_act(act, g_device_sta.fan.f_switch ? 1 : 0);
        count++;
    }
    if (REMOTE_TARGET_BUZZER == target) {
        /* 蜂鸣器开 = 静音关 */
        attrs[count].attr_id = ATTR_MUTE;
        attrs[count].param_len = 1;
        attrs[count].param[0] = !colink_remote_calc_act(act, g_device_sta.mute ? 0 : 1);
        count++;
    }
    return count;
}

/* 延时关闭转倒计时属性(0x9D/0x9F使能 + 0x9E/0xA0时长大端分钟), 返回属性个数 */
static uint8_t colink_remote_build_countdown_attrs(uint8_t target, uint16_t minutes, serial_attribute_t *attrs)
{
    uint8_t count = 0;

    if (colink_remote_hit_light(target)) {
        attrs[count].attr_id = ATTR_LIGHT_COUNTDOWN_EN;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;
        attrs[count].attr_id = ATTR_LIGHT_COUNTDOWN;
        attrs[count].param_len = 4;
        colink_remote_u32_be(minutes, attrs[count].param);
        count++;
    }
    if (colink_remote_hit_fan(target)) {
        /* 设置风扇倒计时时附带风扇开关字段(延时关闭期间风扇保持开启) */
        attrs[count].attr_id = ATTR_FAN_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;
        attrs[count].attr_id = ATTR_FAN_COUNTDOWN_EN;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;
        attrs[count].attr_id = ATTR_FAN_COUNTDOWN;
        attrs[count].param_len = 4;
        colink_remote_u32_be(minutes, attrs[count].param);
        count++;
    }
    return count;
}

/* ========== 各命令处理 ========== */

static void colink_remote_handle_switch(uint8_t *param)
{
    uint8_t act    = param[0];  /* Byte5 动作 */
    uint8_t target = param[1];  /* Byte4 目标 */
    uint32_t delay_s = (uint32_t)param[2] * 5 * 60 + param[3];
    serial_attribute_t attrs[5];
    uint8_t attr_count = 0;

    if (target > REMOTE_TARGET_BUZZER)
        return;

    if (REMOTE_ACT_CANCEL_DELAY == act) {
        /* 取消延时: 关闭对应倒计时并取消本地延时开/翻转动作 */
        COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

        OS_TimerStop(&p->delay_timer);
        p->delay_cfg.en = 0;

        if (colink_remote_hit_light(target)) {
            attrs[attr_count].attr_id = ATTR_LIGHT_COUNTDOWN_EN;
            attrs[attr_count].param_len = 1;
            attrs[attr_count].param[0] = 0;
            attr_count++;
        }
        if (colink_remote_hit_fan(target)) {
            attrs[attr_count].attr_id = ATTR_FAN_COUNTDOWN_EN;
            attrs[attr_count].param_len = 1;
            attrs[attr_count].param[0] = 0;
            attr_count++;
        }
        colink_remote_send_attrs(attrs, attr_count);
        return;
    }

    if (delay_s) {
        if (REMOTE_ACT_OFF == act) {
            /* 延时关闭 -> MCU倒计时, 到期由MCU执行, APP可见 */
            uint16_t minutes = (uint16_t)((delay_s + 59) / 60);

            if (minutes < 1) minutes = 1;
            if (minutes > REMOTE_COUNTDOWN_MAX_MIN) minutes = REMOTE_COUNTDOWN_MAX_MIN;

            attr_count = colink_remote_build_countdown_attrs(target, minutes, attrs);
            colink_remote_send_attrs(attrs, attr_count);
        } else {
            /* 延时开/翻转无倒计时语义, 本地定时器到期后按普通开关下发 */
            COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

            p->delay_cfg.en     = 1;
            p->delay_cfg.act    = act;
            p->delay_cfg.target = target;
            OS_TimerStop(&p->delay_timer);
            OS_TimerChangePeriod(&p->delay_timer, delay_s * 1000);
            Log_i("[Remote] delay act %d target %d after %d s", act, target, delay_s);
        }
        return;
    }

    colink_remote_send_attrs(attrs, colink_remote_build_switch_attrs(act, target, attrs));
}

static uint8_t colink_remote_clamp(int val, uint8_t min, uint8_t max)
{
    if (val < min) return min;
    if (val > max) return max;
    return (uint8_t)val;
}

static void colink_remote_handle_dim(uint8_t *param)
{
    uint8_t type = param[0];    /* Byte5 调光类型 */
    uint8_t br   = param[1];    /* Byte4 亮度/步进量 */
    uint8_t ct   = param[2];    /* Byte3 色温 */
    uint8_t step = (br >= 1 && br <= 100) ? br : REMOTE_DIM_STEP_DEFAULT;
    uint8_t new_br = g_device_sta.light.white_br;
    uint8_t new_ct = g_device_sta.light.white_ct;
    serial_attribute_t attrs[4];
    uint8_t count = 0;

    switch (type) {
        case REMOTE_DIM_BR:
            new_br = colink_remote_clamp(br, 1, 100);
            break;
        case REMOTE_DIM_CT:
            new_ct = colink_remote_clamp(ct, 0, 100);
            break;
        case REMOTE_DIM_BR_CT:
            new_br = colink_remote_clamp(br, 1, 100);
            new_ct = colink_remote_clamp(ct, 0, 100);
            break;
        case REMOTE_DIM_BR_STEP_ADD:
        case REMOTE_DIM_BR_LONG_ADD:
            new_br = colink_remote_clamp(new_br + step, 1, 100);
            break;
        case REMOTE_DIM_BR_STEP_SUB:
        case REMOTE_DIM_BR_LONG_SUB:
            new_br = colink_remote_clamp(new_br - step, 1, 100);
            break;
        case REMOTE_DIM_CT_STEP_ADD:
        case REMOTE_DIM_CT_LONG_ADD:
            new_ct = colink_remote_clamp(new_ct + step, 0, 100);
            break;
        case REMOTE_DIM_CT_STEP_SUB:
        case REMOTE_DIM_CT_LONG_SUB:
            new_ct = colink_remote_clamp(new_ct - step, 0, 100);
            break;
        default:
            /* 变化速度/循环步进/步进结束等: 不映射设备状态 */
            Log_i("[Remote] dim type 0x%02x unsupported", type);
            return;
    }

    /* 灯未开或非白光模式: 开灯并切白光 */
    if (!g_device_sta.light.l_switch || g_device_sta.light.l_type != L_TYPE_WHITE) {
        attrs[count].attr_id = ATTR_LIGHT_MODE;
        attrs[count].param_len = 1;
        attrs[count].param[0] = (uint8_t)L_TYPE_WHITE;
        count++;
        attrs[count].attr_id = ATTR_LIGHT_TOTAL_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;
        attrs[count].attr_id = ATTR_WHITE_LIGHT_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;
    }
    attrs[count].attr_id = ATTR_WHITE_LIGHT_CFG;
    attrs[count].param_len = 2;
    attrs[count].param[0] = new_br;
    attrs[count].param[1] = new_ct;
    count++;

    colink_remote_send_attrs(attrs, count);
}

static void colink_remote_handle_fan_speed(uint8_t *param)
{
    uint8_t gear = param[0];
    uint8_t speed_max = g_dev_cap.fan.speed_max ? g_dev_cap.fan.speed_max : 6;
    uint8_t speed;
    serial_attribute_t attrs[3];
    uint8_t count = 0;

    if (gear >= 1 && gear <= 6) {
        speed = colink_remote_clamp(gear, 1, speed_max);
    } else if (REMOTE_SPEED_STEP_ADD == gear) {
        uint8_t cur = g_device_sta.fan.f_switch ? g_device_sta.fan.f_speed : 0;
        speed = colink_remote_clamp(cur + 1, 1, speed_max);
    } else if (REMOTE_SPEED_STEP_SUB == gear) {
        if (!g_device_sta.fan.f_switch)
            return;     /* 关闭状态下减档无意义 */
        speed = colink_remote_clamp(g_device_sta.fan.f_speed - 1, 1, speed_max);
    } else {
        return;
    }

    /* 关闭状态下档位/加档需先开机 */
    if (!g_device_sta.fan.f_switch) {
        attrs[count].attr_id = ATTR_FAN_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;
    }
    attrs[count].attr_id = ATTR_FAN_MODE;
    attrs[count].param_len = 1;
    attrs[count].param[0] = (uint8_t)FAN_MODE_MANUAL;
    count++;
    attrs[count].attr_id = ATTR_FAN_SPEED;
    attrs[count].param_len = 1;
    attrs[count].param[0] = speed;
    count++;

    colink_remote_send_attrs(attrs, count);
}

static void colink_remote_handle_fan_mode(uint8_t *param)
{
    uint8_t act  = param[0];    /* Byte5: 开(0x01)/关(0x00) */
    uint8_t mode = param[1];    /* Byte4: 自然风/舒适风/睡眠风 */
    serial_attribute_t attrs[2];
    uint8_t count = 0;

    if (REMOTE_ACT_ON != act && REMOTE_ACT_OFF != act)
        return;

    if (REMOTE_ACT_ON == act) {
        /* 开启风模式需附带风扇开关字段(关闭状态下需打开, 与档位调节语义一致) */
        attrs[count].attr_id = ATTR_FAN_SW;
        attrs[count].param_len = 1;
        attrs[count].param[0] = 1;
        count++;

        switch (mode) {
            case 0x00: attrs[count].param[0] = (uint8_t)FAN_MODE_NATURE;  break;
            case 0x01: attrs[count].param[0] = (uint8_t)FAN_MODE_COMFORT; break;
            case 0x02: attrs[count].param[0] = (uint8_t)FAN_MODE_SLEEP;   break;
            default: return;
        }
    } else {
        /* 关闭风模式回到手动档位风, 不附带开关避免关机状态下误开机 */
        attrs[count].param[0] = (uint8_t)FAN_MODE_MANUAL;
    }
    attrs[count].attr_id = ATTR_FAN_MODE;
    attrs[count].param_len = 1;
    count++;

    colink_remote_send_attrs(attrs, count);
}

static void colink_remote_handle_fan_dir(uint8_t *param)
{
    uint8_t dir = param[0];
    uint8_t val;
    serial_attribute_t attrs[1];

    switch (dir) {
        case 0x00:  /* 正转 */
            val = (uint8_t)FAN_DIR_FORWARD;
            break;
        case 0x01:  /* 反转 */
            val = (uint8_t)FAN_DIR_REVERSE;
            break;
        case 0x02:  /* 翻转 */
            val = (FAN_DIR_FORWARD == g_device_sta.fan.f_direction)
                  ? (uint8_t)FAN_DIR_REVERSE : (uint8_t)FAN_DIR_FORWARD;
            break;
        default:
            return;
    }
    attrs[0].attr_id = ATTR_FAN_DIR;
    attrs[0].param_len = 1;
    attrs[0].param[0] = val;

    colink_remote_send_attrs(attrs, 1);
}

static void colink_remote_handle_fan_rock(uint8_t *param)
{
    uint8_t rock = param[0];
    uint8_t val;
    serial_attribute_t attrs[1];

    switch (rock) {
        case 0x00:  /* 开启摇头 */
            val = 1;
            break;
        case 0x01:  /* 关闭摇头 */
            val = 0;
            break;
        case 0x02:  /* 翻转 */
            val = g_device_sta.fan.f_rock ? 0 : 1;
            break;
        default:
            return;
    }
    attrs[0].attr_id = ATTR_FAN_ROCK;
    attrs[0].param_len = 1;
    attrs[0].param[0] = val;

    colink_remote_send_attrs(attrs, 1);
}

static void colink_remote_handle_study(uint8_t *param, FrameContent *cmd)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

    switch (param[0]) {
        case REMOTE_STUDY_EXIT:
            p->study_en = 0;
            OS_TimerStop(&p->timer);
            colink_remote_light_ind(0);
            Log_i("[Remote] exit study mode");
            break;

        case REMOTE_STUDY_ENTER:
            colink_remote_study_enter(REMOTE_STUDY_TIMEOUT_MS);
            break;

        case REMOTE_STUDY_CLEAR_ALL:
            colink_remote_clear_all();
            p->study_en = 0;
            OS_TimerStop(&p->timer);
            colink_remote_light_ind(0);
            break;

        case REMOTE_STUDY_PAIR:
            if (p->study_en) {
                colink_remote_bind(cmd->addr, cmd->group);
                p->study_en = 0;
                OS_TimerStop(&p->timer);
                colink_remote_light_ind(0);
            } else {
                Log_i("[Remote] pair req but not in study mode, ignore");
            }
            break;

        case REMOTE_STUDY_CLEAR_CUR:
            colink_remote_unbind(cmd->addr);
            break;

        case REMOTE_STUDY_PAIR_NET:
            Log_i("[Remote] enter pairing(net config)");
            get_colink_mcu_handle()->reset_factory();
            break;

        default:
            break;
    }
}

/* ========== 静态库指令回调 ========== */

static void colink_remote_cmd_parse_cbk(FrameContent *cmd)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();

    Log_i("[Remote] addr 0x%08x, group %d, cmd 0x%02x, study %d",
          cmd->addr, cmd->group, cmd->cmd, p_remote_drv->study_en);
    hexdump(LOG_LVL_INFO, (const char *)"remote param", cmd->param, 6);

    /* 学习模式: 记录绑定关系, 不执行控制 */
    if (p_remote_drv->study_en) {
        if (REMOTE_CMD_STUDY == cmd->cmd) {
            colink_remote_handle_study(cmd->param, cmd);
            return;
        }
        /* 收到任意有效控制数据 -> 绑定该遥控器 */
        colink_remote_bind(cmd->addr, cmd->group);
        p_remote_drv->study_en = 0;
        OS_TimerStop(&p_remote_drv->timer);
        colink_remote_light_ind(0);
        return;
    }

    /* 学习/清码指令始终处理 */
    if (REMOTE_CMD_STUDY == cmd->cmd) {
        colink_remote_handle_study(cmd->param, cmd);
        return;
    }

    /* 正常模式: 仅处理已绑定遥控器(addr+group 匹配) */
    if (!colink_remote_is_bound(cmd->addr, cmd->group)) {
        Log_i("[Remote] not bound, ignore");
        return;
    }

    switch (cmd->cmd) {
        case REMOTE_CMD_SWITCH:
            colink_remote_handle_switch(cmd->param);
            break;
        case REMOTE_CMD_DIM:
            colink_remote_handle_dim(cmd->param);
            break;
        case REMOTE_CMD_FAN_SPEED:
            colink_remote_handle_fan_speed(cmd->param);
            break;
        case REMOTE_CMD_FAN_MODE:
            colink_remote_handle_fan_mode(cmd->param);
            break;
        case REMOTE_CMD_FAN_DIR:
            colink_remote_handle_fan_dir(cmd->param);
            break;
        case REMOTE_CMD_FAN_ROCK:
            colink_remote_handle_fan_rock(cmd->param);
            break;
        default:
            Log_i("[Remote] cmd 0x%02x unsupported", cmd->cmd);
            break;
    }
}

/* 学习模式指示(灯控模块未启用, 预留) */
static void colink_remote_light_ind(uint8_t en)
{
    LN_UNUSED(en);
}

/**
 * @brief 进入学习/配对模式
 *
 * ChangePeriod对未运行的定时器会自动启动, 已运行则以新周期重新计时的语义
 */
static void colink_remote_study_enter(uint32_t timeout_ms)
{
    COLINK_REMOTE_DRIVER_ADAPTER *p = colink_remote_get_info();

    p->study_en = 1;
    colink_remote_light_ind(1);
    OS_TimerChangePeriod(&p->timer, timeout_ms);
    Log_i("[Remote] enter study mode, timeout %d ms", timeout_ms);
}

static void colink_remote_pair_timer_cbk(void *arg)
{
    LN_UNUSED(arg);
    Log_i("study timeout");
    s_colinkRemoteDrvAdapter.study_en = 0;
    colink_remote_light_ind(0);
}

static void colink_remote_delay_timer_cbk(void *arg)
{
    LN_UNUSED(arg);
    Log_i("delay action timeout");
    /* 转投递到本任务执行, 避免在定时器上下文做串口/云端操作 */
    colink_remote_msg_send(COLINK_REMOTE_MSG_DELAY_ACT, NULL, 0);
}


static void colink_remote_ctl_task_entry(void *params)
{
    LN_UNUSED(params);
    colink_remote_msg_t msg = {0};
    COLINK_REMOTE_DRIVER_ADAPTER *p_remote_drv = colink_remote_get_info();

    while(1)
    {
        if(OS_OK == OS_QueueReceive(&p_remote_drv->queue, (void *)&msg, OS_WAIT_FOREVER))
        {
            switch (msg.id)
            {
                case COLINK_REMOTE_MSG_STUDY:
                {
                    Log_i("COLINK_REMOTE_MSG_STUDY");
                    colink_remote_study_enter(REMOTE_STUDY_TIMEOUT_MS);
                }
                    break;

                case COLINK_REMOTE_MSG_SCAN_RPT:
                {
                    uint8_t *scan_data = (uint8_t *)msg.msg;
                    coolkitLightSmartCmdParse(scan_data, msg.len);
                    if(p_remote_drv->scam_data_count > 0)
                        p_remote_drv->scam_data_count--;
                }
                    break;

                case COLINK_REMOTE_MSG_DELAY_ACT:
                {
                    remote_delay_cfg_t *cfg = &p_remote_drv->delay_cfg;
                    serial_attribute_t attrs[5];

                    if (!cfg->en)
                        break;
                    cfg->en = 0;

                    Log_i("COLINK_REMOTE_MSG_DELAY_ACT act %d target %d", cfg->act, cfg->target);
                    colink_remote_send_attrs(attrs, colink_remote_build_switch_attrs(cfg->act, cfg->target, attrs));
                }
                    break;

                default:
                    break;
            }
            if(msg.msg)
                OS_Free(msg.msg);
        }
    }
}

void colink_remote_msg_send(uint16_t msg_id, void *msg, uint16_t length)
{
    colink_remote_msg_t s_msg;

    if(!s_colinkRemoteDrvAdapter.queue.handle)
        return;
    s_msg.id = msg_id;
    s_msg.len = length;
    if(length) {
        s_msg.msg = OS_Malloc(length);
        memcpy(s_msg.msg, msg, length);
    } else {
        s_msg.msg = NULL;
    }

    OS_QueueSend(&s_colinkRemoteDrvAdapter.queue, &s_msg, OS_WAIT_FOREVER);
}

void colink_remote_control_init(void)
{
    size_t r_len = 0;

    Log_i("colink_remote_control_init");
    memset(&s_colinkRemoteDrvAdapter, 0, sizeof(COLINK_REMOTE_DRIVER_ADAPTER));

    /* 恢复已绑定的遥控器列表 */
    if (ln_kv_has_key((const char *)DEVICE_COLINK_REMOTE_CTL)) {
        ln_kv_get((const char *)DEVICE_COLINK_REMOTE_CTL, (void *)s_colinkRemoteDrvAdapter.remote,
                  sizeof(remote_dev_t) * COLINK_REMOTE_DEV_MAX, &r_len);
        for (int i = 0; i < COLINK_REMOTE_DEV_MAX; i++) {
            if (s_colinkRemoteDrvAdapter.remote[i].en)
                s_colinkRemoteDrvAdapter.remote_dev_num++;
        }
        Log_i("restore remote dev %d", s_colinkRemoteDrvAdapter.remote_dev_num);
    }

    /* 初始化遥控器静态库, 注册指令解析回调 */
    coolkitLightSmartInit(colink_remote_cmd_parse_cbk);

    if(OS_OK != OS_QueueCreate(&s_colinkRemoteDrvAdapter.queue, COLINK_REMOTE_SCAN_DATA_QUE, sizeof(colink_remote_msg_t)))
    {
        LN_ASSERT(1);
    }

    if(OS_OK != OS_ThreadCreate(&s_colinkRemoteDrvAdapter.thread, "ColinkRemote", colink_remote_ctl_task_entry, NULL, OS_PRIORITY_BELOW_NORMAL, 2 * 1024))
    {
        LN_ASSERT(1);
    }

    /* 学习模式超时定时器 */
    if(OS_OK != OS_TimerCreate(&s_colinkRemoteDrvAdapter.timer, OS_TIMER_ONCE, colink_remote_pair_timer_cbk, NULL, REMOTE_STUDY_TIMEOUT_MS))
    {
        LN_ASSERT(1);
    }

    /* 遥控器延时开/翻转定时器 */
    if(OS_OK != OS_TimerCreate(&s_colinkRemoteDrvAdapter.delay_timer, OS_TIMER_ONCE, colink_remote_delay_timer_cbk, NULL, 5000))
    {
        LN_ASSERT(1);
    }

    /* 上电自动进入遥控器配对模式, 10s内收到任意有效遥控数据即绑定, 超时退出 */
    colink_remote_study_enter(REMOTE_STUDY_BOOT_TIMEOUT_MS);
}

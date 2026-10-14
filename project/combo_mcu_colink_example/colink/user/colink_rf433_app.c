/**
 * @file colink_rf433_app.c
 * @brief 433 遥控器应用层组件，LN882H/colink 适配版（仅本地功能）
 * @version 1.2
 *
 * 适配说明（相对原 Tuya 实现）：
 *  - OS/类型改用 OSAL + stdint；
 *  - 遥控列表以原始字节存 ln_kv(DEVICE_COLINK_RF433_LIST)，去掉 base64 + cJSON 包装；
 *  - 云端上报(dev_report_dp_raw_sync 等)为 TODO 桩，本地版不实现；
 *  - 未提供控制回调时，内置默认回调把 REMOTE_CTRL_* 映射到插座控制(colink_plug_msg_send)。
 *
 * @copyright Copyright © HANGZHOU 2020 Tuya Inc. All rights reserved.
 *          LN882H platform adaptation (local-only).
 */
#include "colink_rf433_app.h"
#include "colink_rf433_drv.h"
#include "colink_user_config.h"

#include <string.h>
#include "osal/osal.h"
#include "ln_kv_api.h"
#include "usr_ctrl.h"
#include "colink_define.h"
#include "colink_plug_control.h"
#include "colink_light_control.h"

// 版本号
#define APP_REMOTE_VER_MAJOR 1
#define APP_REMOTE_VER_MINOR 2
#define APP_REMOTE_VER_PATCH 0
/***********************************************************
*************************micro define***********************
***********************************************************/

#define DETECT_REMOTE_PERIOD 10000 // 添加遥控器时扫描时间

// 遥控器命令
#define REMOTE_CMD_EXIT   0 // 遥控器命令 - 退出
#define REMOTE_CMD_ADD    1 // 遥控器命令 - 添加
#define REMOTE_CMD_FINISH 2 // 遥控器命令 - 已添加
#define REMOTE_CMD_CLEAR  3 // 清空所有数据

// 遥控器列表协议：3byte地址码+4byte通道控制信息，共7个字节
#define LIST_PROTOCOL_LEN 7  // 每一个控制协议帧长度
#define REMOTE_MAX_NUM    30 // 最多支持的数量

// 云端上报暂未实现（本地版）
#define UPLOAD_SYN_TIME   5

/***********************************************************
*************************typedef define*********************
***********************************************************/
#pragma pack(1)
// 每一个字节代表4个通道
typedef struct {
    // 每2个bit，代表一个通道状态，00关闭，01开启，10状态切换
    uint8_t ch0 : 2;
    uint8_t ch1 : 2;
    uint8_t ch2 : 2;
    uint8_t ch3 : 2;
} REMOTE_LIST_CTRL_S;

// 每一帧数据类型：3字节遥控地址码+4字节控制码
typedef struct {
    uint8_t              addr[3];              // 遥控器地址码
    REMOTE_LIST_CTRL_S   dev_ch[4];            // 4个字节共能控制16个通道
} REMOTE_LIST_PROT_S;
#pragma pack()

// 遥控器控制结构体
typedef struct {
    uint32_t              num;                 // 遥控器的数量
    REMOTE_LIST_PROT_S   *p_buf;               // 遥控器列表的内存块指针
    REMOTE_CTRL_CALLBACK  ctrl_cb;             // 应用层执行遥控器命令回调
    REMOTE_STAT_CALLBACK  stat_cb;             // 应用层状态回调函数
} REMOTE_LIST_PARA_S;

// 遥控器配置结构体
typedef struct {
    uint8_t       is_prod;        // 是否是产测模式
    REMOTE_MODE_E mode;           // 当前运行模式
    uint8_t       recv_addr[3];   // 当前接收到的遥控器地址码
} REMOTE_CFG_S;

/***********************************************************
*************************variable define********************
***********************************************************/
static REMOTE_LIST_PARA_S sg_remote_list;
static REMOTE_CFG_S       sg_remote_cfg;

static OS_Timer_t sg_remote_add_tm; // 用于添加遥控器时退出添加模式
static bool g_is_add_mode = false;
static uint8_t sg_remote_local_add_ch = 0;

static void    __add_remote_timer_cb(void *arg);
static uint8_t __get_remote_list_data(void);
static int     __remote_list_msg_analysis(uint8_t *p_data, uint8_t num);
static int     __read_remote_list_msg(uint8_t **p_data, uint8_t *len);
static int     __save_remote_list_msg(uint8_t *p_data, uint32_t num);
static int     __upload_add_remote_addr(uint8_t cmd, uint8_t dpid);
static int     __remote_list_local_msg_handle(void);

/***********************************************************
*************************function define********************
***********************************************************/

/********************************************** flash (ln_kv) *************************************************************/

/**
 * @brief 读取遥控器list数据（原始字节，存于 ln_kv）；
 *        注意：函数内部会申请内存,外部调用后需要释放！！
 * @param p_data 成功则为申请的内存地址，否则为NULL
 * @param len    成功则为数据长度，失败/空则为0
 * @return 0 成功(含列表为空)，<0 失败
 */
static int __read_remote_list_msg(uint8_t **p_data, uint8_t *len)
{
    if (p_data == NULL || len == NULL) {
        return -1;
    }

    *p_data = NULL;
    *len = 0;

    if (!ln_kv_has_key(DEVICE_COLINK_RF433_LIST)) {
        // 列表为空，返回成功
        return 0;
    }

    uint8_t *p_buf = (uint8_t *)OS_Malloc(LIST_PROTOCOL_LEN * (REMOTE_MAX_NUM + 1));
    if (NULL == p_buf) {
        Log_e("malloc rf433 list err");
        return -2;
    }
    memset(p_buf, 0, LIST_PROTOCOL_LEN * (REMOTE_MAX_NUM + 1));

    size_t r_len = 0;
    if (KV_ERR_NONE != ln_kv_get(DEVICE_COLINK_RF433_LIST, p_buf, LIST_PROTOCOL_LEN * (REMOTE_MAX_NUM + 1), &r_len)) {
        Log_e("ln_kv_get rf433 list err");
        OS_Free(p_buf);
        return -3;
    }

    // 取 7 字节对齐的有效长度
    *len = (uint8_t)((r_len / LIST_PROTOCOL_LEN) * LIST_PROTOCOL_LEN);
    // 截断到上限,兼容历史超限数据(如旧固件存了31条,下次保存自动覆盖为合法长度)
    if (*len > LIST_PROTOCOL_LEN * REMOTE_MAX_NUM) {
        Log_w("rf433 list truncate %d -> %d", *len, LIST_PROTOCOL_LEN * REMOTE_MAX_NUM);
        *len = LIST_PROTOCOL_LEN * REMOTE_MAX_NUM;
    }
    if (*len == 0) {
        OS_Free(p_buf);
        return 0; // 无有效数据
    }
    *p_data = p_buf;
    return 0;
}

/**
 * @brief 保存原始字节的遥控列表到 ln_kv
 * @param p_data 7个字节为一组遥控控制组的源数据
 * @param num    字节数量
 * @return 0 成功，<0 失败
 */
static int __save_remote_list_msg(uint8_t *p_data, uint32_t num)
{
    if (p_data == NULL || num == 0) {
        return -1;
    }

    if (KV_ERR_NONE != ln_kv_set(DEVICE_COLINK_RF433_LIST, p_data, num)) {
        Log_e("ln_kv_set rf433 list err");
        return -2;
    }
    return 0;
}

/**
 * @brief 清空本地存储遥控器列表内容,释放运行堆空间
 * @return 0 成功
 */
static int __clear_remote_list_msg(void)
{
    if (sg_remote_list.p_buf != NULL) {
        OS_Free(sg_remote_list.p_buf);
        sg_remote_list.p_buf = NULL;
    }
    ln_kv_del(DEVICE_COLINK_RF433_LIST);
    return 0;
}

/**
 * @brief 读取并解析 ln_kv 数据
 * @return 遥控器列表字节数
 */
static uint8_t __get_remote_list_data(void)
{
    uint8_t *p_data = NULL;
    uint8_t  read_len = 0;

    int op_ret = __read_remote_list_msg(&p_data, &read_len);
    if (0 != op_ret || p_data == NULL || read_len == 0) {
        Log_i("rf433 list empty or read err:%d", op_ret);
        return 0;
    }

    __remote_list_msg_analysis(p_data, read_len);
    OS_Free(p_data); // 需要释放内存

    return read_len;
}

/********************************************** data handle *************************************************************/

/**
 * @brief 检测遥控是否已在列表里存在
 *
 * @param p_addr 需要检测的遥控码地址,共3个字节
 * @param p_list_idx 如果找到，输出list下标；如果不需要此下标，设置为NULL即可
 * @return 1 - 未存在； 0 - 已存在或地址码错误
 */
static uint8_t ___is_not_exist_in_remote_list(uint8_t *p_addr, uint8_t *p_list_idx)
{
    if (sg_remote_list.p_buf == NULL) {
        return 1; // 从未添加过
    }

    if ((NULL == p_addr) || (p_addr[0] == 0 && p_addr[1] == 0 && p_addr[2] == 0)) {
        Log_e("remote addr is zero! or 00-00-00");
        return 1; // 需要检测的为0或者为空
    }

    uint8_t list_idx = 0;
    for (list_idx = 0; list_idx < sg_remote_list.num; list_idx++) {
        if (p_addr[0] == sg_remote_list.p_buf[list_idx].addr[0] &&
            p_addr[1] == sg_remote_list.p_buf[list_idx].addr[1] &&
            p_addr[2] == sg_remote_list.p_buf[list_idx].addr[2]) {
            if (p_list_idx) {
                *p_list_idx = list_idx;
            }
            return 0; // 已存在
        }
    }

    return 1; // 列表里未存在
}

/**
 * @brief 解析遥控器列表，添加到运行内存中
 * @param p_data 数据,此数据是raw数据
 * @param num 字节数量
 * @return 0 成功，<0 失败
 */
static int __remote_list_msg_analysis(uint8_t *p_data, uint8_t num)
{
    if ((p_data == NULL) || (num == 0) || (num % LIST_PROTOCOL_LEN)) {
        return -1;
    }

    uint32_t len = num * sizeof(REMOTE_LIST_PROT_S);
    REMOTE_LIST_PROT_S *p_remote = (REMOTE_LIST_PROT_S *)OS_Malloc(len);
    if (p_remote == NULL) {
        Log_e("malloc running mem err");
        return -2;
    }
    memset(p_remote, 0, len);

    uint8_t list_idx = 0;
    uint8_t remote_idx = 0;
    for (list_idx = 0; list_idx < num / LIST_PROTOCOL_LEN; list_idx++) {
        // 7个一组检测遥控地址码:全0地址码与重复地址码直接跳过
        uint8_t *p_addr = &p_data[LIST_PROTOCOL_LEN * list_idx];
        if (p_addr[0] == 0 && p_addr[1] == 0 && p_addr[2] == 0) {
            continue;
        }

        // 与本次已收录的条目查重(不能依赖sg_remote_list.p_buf,它还是旧列表)
        uint8_t dup_idx = 0;
        for (dup_idx = 0; dup_idx < remote_idx; dup_idx++) {
            if (p_addr[0] == p_remote[dup_idx].addr[0] &&
                p_addr[1] == p_remote[dup_idx].addr[1] &&
                p_addr[2] == p_remote[dup_idx].addr[2]) {
                break;
            }
        }
        if (dup_idx < remote_idx) {
            Log_w("rf433 dup addr[%02x %02x %02x], skip", p_addr[0], p_addr[1], p_addr[2]);
            continue;
        }

        // 控制字段解析
        memcpy(&p_remote[remote_idx].addr[0], p_addr, sizeof(REMOTE_LIST_PROT_S));
        Log_i("running rf433 list[%d]:addr[%02x %02x %02x]", remote_idx,
              p_remote[remote_idx].addr[0], p_remote[remote_idx].addr[1], p_remote[remote_idx].addr[2]);
        remote_idx++;
    }

    if (remote_idx == 0) {
        Log_e("no msg invalid.");
        OS_Free(p_remote);
        if (sg_remote_list.p_buf != NULL) {
            OS_Free(sg_remote_list.p_buf);
            sg_remote_list.p_buf = NULL;
        }
        sg_remote_list.num = 0;
        return -3;
    }

    // data是全量的,新列表构建完成后再释放旧列表
    if (sg_remote_list.p_buf != NULL) {
        OS_Free(sg_remote_list.p_buf);
    }
    // num必须是实际收录条数,否则查重和协议处理按下标访问会越界
    sg_remote_list.num = remote_idx;
    sg_remote_list.p_buf = p_remote;
    Log_i("analysis rf433 list message success! num:[%d]", sg_remote_list.num);
    return 0;
}

/********************************************** upload (TODO 桩) *************************************************************/

/**
 * @brief 上报遥控器添加/清空命令（云端，本地版为桩）
 * @param cmd 遥控器命令
 * @param dpid DP点（未用）
 * @return 0
 */
static int __upload_add_remote_addr(uint8_t cmd, uint8_t dpid)
{
    (void)cmd;
    (void)dpid;
    // TODO: 本地版暂不上报；云端接入后在此用 colinkSendUpdate 实现
    return 0;
}

/********************************************** control *************************************************************/

/**
 * @brief 本地添加遥控器，需要直接添加默认列表到最后
 * @return 0 成功，<0 失败
 */
static int __remote_list_local_msg_handle(void)
{
    int op_ret = 0;

    // 读取 ln_kv 的遥控器列表,函数内会申请内存p_data
    uint8_t *p_data = NULL;
    uint8_t  read_len = 0;
    op_ret = __read_remote_list_msg(&p_data, &read_len);
    if (0 != op_ret) {
        Log_e("__read_remote_list_msg err:%d", op_ret);
        return op_ret;
    }

    // 默认添加：addr + 00 00 00 03
    uint8_t dft_list[LIST_PROTOCOL_LEN] = {0};
    dft_list[0] = sg_remote_cfg.recv_addr[0];
    dft_list[1] = sg_remote_cfg.recv_addr[1];
    dft_list[2] = sg_remote_cfg.recv_addr[2];
    dft_list[LIST_PROTOCOL_LEN - 1] = 0x03 << (sg_remote_local_add_ch * 2);

    // 检测是否已存在
    if (0 == ___is_not_exist_in_remote_list(dft_list, NULL)) {
        Log_i("local addr is exist already");
        if (p_data) {
            OS_Free(p_data);
        }
        __upload_add_remote_addr(REMOTE_CMD_FINISH, 0);
        return 0;
    }

    // 申请一个新内存，在原基础上增加7个字节存放新遥控器
    uint8_t *buf = (uint8_t *)OS_Malloc(read_len + LIST_PROTOCOL_LEN + 1);
    if (NULL == buf) {
        Log_e("malloc rf433 list err");
        if (p_data) {
            OS_Free(p_data);
        }
        return -1;
    }

    if (p_data) {
        memcpy(buf, p_data, read_len);
        OS_Free(p_data);
    }
    memcpy(&buf[read_len], dft_list, LIST_PROTOCOL_LEN);
    read_len += LIST_PROTOCOL_LEN;

    // 解析并保存的数据
    __remote_list_msg_analysis(buf, read_len);
    __save_remote_list_msg(buf, read_len);

    // TODO: 云端上报本地版暂不实现

    OS_Free(buf);
    return 0;
}

/**
 * @brief 遥控器接受处理函数，处理需要执行的回调函数
 * @param list_idx 遥控器列表序号
 */
static void __remote_list_protocol_handle(uint8_t list_idx)
{
    // 遥控器数量不超过30个
    if (sg_remote_list.p_buf == NULL || list_idx >= REMOTE_MAX_NUM || list_idx >= sg_remote_list.num) {
        Log_e("list index input err:%d", list_idx);
        return;
    }

    // 通断器暂时只支持4个通道
    REMOTE_LIST_CTRL_S *p_dev_ch = &sg_remote_list.p_buf[list_idx].dev_ch[3];
    Log_i("[1:close 2:open 3:triger] cmd:[%d,%d,%d,%d]", p_dev_ch->ch0, p_dev_ch->ch1, p_dev_ch->ch2, p_dev_ch->ch3);

    REMOTE_CTRL_S p_ctrl[4];
    uint8_t i = 0;

    memset(&p_ctrl[0], 0, sizeof(p_ctrl));

    if (p_dev_ch->ch0) { p_ctrl[i].ctrl_ch = 0; p_ctrl[i].cmd = p_dev_ch->ch0; i++; }
    if (p_dev_ch->ch1) { p_ctrl[i].ctrl_ch = 1; p_ctrl[i].cmd = p_dev_ch->ch1; i++; }
    if (p_dev_ch->ch2) { p_ctrl[i].ctrl_ch = 2; p_ctrl[i].cmd = p_dev_ch->ch2; i++; }
    if (p_dev_ch->ch3) { p_ctrl[i].ctrl_ch = 3; p_ctrl[i].cmd = p_dev_ch->ch3; i++; }

    // 控制回调
    if (sg_remote_list.ctrl_cb && i > 0) {
        sg_remote_list.ctrl_cb(p_ctrl, i);
    }

    // 状态回调
    if (sg_remote_list.stat_cb) {
        sg_remote_list.stat_cb(STAT_RECV_SUCCESS);
    }
}

/**
 * @brief 处理接受模式下的处理
 * @param[in] addr 遥控器地址码地址
 */
static void __remote_hanle_in_normal_mode(uint8_t *addr)
{
    switch (sg_remote_cfg.mode) {
    case REMOTE_MODE_ADD: {
        // 不管成不成功，只上报一次关闭（本地版上报为桩）
        if (OS_TimerIsActive(&sg_remote_add_tm)) {
            OS_TimerStop(&sg_remote_add_tm);
        }
        sg_remote_cfg.mode = REMOTE_MODE_DETECT; // 添加完成后进入接受模式
        __upload_add_remote_addr(REMOTE_CMD_ADD, 0);
        g_is_add_mode = false;
        colink_light_set_conn_state();
        if (sg_remote_list.stat_cb) {
            sg_remote_list.stat_cb(STAT_PAIR_OK); // 配对成功
        }
    } break;

    case REMOTE_MODE_ADD_LOCAL: {
        // 本地按键添加遥控器
        if (OS_TimerIsActive(&sg_remote_add_tm)) {
            OS_TimerStop(&sg_remote_add_tm);
        }
        sg_remote_cfg.mode = REMOTE_MODE_DETECT;
        g_is_add_mode = false;
        colink_light_set_conn_state();
        Log_i("finish local add remote");
        __remote_list_local_msg_handle();
        if (sg_remote_list.stat_cb) {
            sg_remote_list.stat_cb(STAT_PAIR_OK); // 配对成功
        }
    } break;

    // 正常接受模式
    case REMOTE_MODE_DETECT: {
        uint8_t list_idx = 0xFF;
        if (___is_not_exist_in_remote_list(addr, &list_idx)) {
            // 遥控器不存在，或者地址码错误
            if (sg_remote_list.stat_cb) {
                sg_remote_list.stat_cb(STAT_RECV_NOT_EXIST);
            }
            Log_w("[rf433] recv not in list!");
        } else {
            // 接受遥控器成功，且在遥控器列表中
            __remote_list_protocol_handle(list_idx);
        }
    } break;

    default: {
        Log_e("[rf433] error mode:%d", sg_remote_cfg.mode);
    } break;
    }
}

/**
 * @brief 获取遥控器回调
 * @param[in] remote_addr 24bit 遥控器码（低3字节有效）
 */
static void __remote_drv_recv_handle(uint32_t remote_addr)
{
    sg_remote_cfg.recv_addr[0] = remote_addr & 0xFF;
    sg_remote_cfg.recv_addr[1] = (remote_addr >> 8) & 0xFF;
    sg_remote_cfg.recv_addr[2] = (remote_addr >> 16) & 0xFF;
    Log_i("recv 433 addr[%02x-%02x-%02x]",
          sg_remote_cfg.recv_addr[0], sg_remote_cfg.recv_addr[1], sg_remote_cfg.recv_addr[2]);

    if (sg_remote_cfg.is_prod) {
        // 如果是产测，直接执行翻转通道0的状态
        REMOTE_CTRL_S p_ctrl[1] = {{0, REMOTE_CTRL_TRIG}};
        if (sg_remote_list.ctrl_cb) {
            Log_i("[prod] remote exe callback!");
            sg_remote_list.ctrl_cb(p_ctrl, 1);
        }
    } else {
        // 正常工作模式
        __remote_hanle_in_normal_mode(sg_remote_cfg.recv_addr);
    }
}

/**
 * @brief 默认控制回调：把 REMOTE_CTRL_* 映射到 colink 插座控制
 */
static void __rf433_default_ctrl_cb(REMOTE_CTRL_S *p_ctrl, uint8_t num)
{
    uint8_t i;
    for (i = 0; i < num; i++) {
        usrPlugCtlEvt evt;
        switch (p_ctrl[i].cmd) {
        case REMOTE_CTRL_CLOSE: evt.op = COLINK_PLUG_OPR_OFF;    break;
        case REMOTE_CTRL_OPEN:  evt.op = COLINK_PLUG_OPR_ON;     break;
        case REMOTE_CTRL_TRIG:  evt.op = COLINK_PLUG_OPR_TOGGLE; break;
        default: continue;
        }
        evt.ch = p_ctrl[i].ctrl_ch + 1; // ctrl_ch 0..3 -> 插座 ch 1..4（0=全通道）
        colink_plug_msg_send(COLINK_PLUG_BUTTON_PRESS, &evt, sizeof(usrPlugCtlEvt));
        Log_i("rf433 ctrl ch=%d op=%d", evt.ch, evt.op);
    }
}

/************************************************ timer ***********************************************************/

/**
 * @brief 用于添加遥控器时的检测扫描定时器
 *        添加需要10s内完成，否则会超时退出添加模式
 * @param arg 未用
 */
static void __add_remote_timer_cb(void *arg)
{
    (void)arg;
    OS_TimerStop(&sg_remote_add_tm);
    sg_remote_cfg.mode = REMOTE_MODE_DETECT;
    g_is_add_mode = false;
    colink_light_set_conn_state();
    if (sg_remote_list.stat_cb) {
        sg_remote_list.stat_cb(STAT_PAIR_TIMEOUT); // 配对超时
    }
}

/********************************************** interface *************************************************************/

/**
 * @brief rf433遥控器初始化函数（本地版）
 *
 * @param is_prod_mode 是否为产测模式
 */
void colink_rf433_init(REMOTE_DRV_S *remote_cfg, uint8_t is_prod_mode)
{
    static uint8_t is_433_init = 0;

    if (is_433_init) {
        Log_e("rf433 init before");
        return;
    }

    // 控制回调：内置默认插座控制
    sg_remote_list.ctrl_cb = __rf433_default_ctrl_cb;

    // 设置产测标志
    sg_remote_cfg.is_prod = is_prod_mode;

    // 添加遥控的定时器
    OS_TimerCreate(&sg_remote_add_tm, OS_TIMER_ONCE, __add_remote_timer_cb, NULL, DETECT_REMOTE_PERIOD);

    // 读取遥控器列表数据
    __get_remote_list_data();

    int op_ret = colink_remote_driver_init(remote_cfg, __remote_drv_recv_handle);
    if (0 != op_ret) {
        Log_e("rf433 init hardware fail:%d", op_ret);
        return;
    }

    if (sg_remote_list.num == 0) {
        Log_i("rf433 list is empty");
    }
    sg_remote_cfg.mode = REMOTE_MODE_DETECT;

    is_433_init = 1;
    Log_i("[rf433] init success! Ver:[%d.%d.%d]", APP_REMOTE_VER_MAJOR, APP_REMOTE_VER_MINOR, APP_REMOTE_VER_PATCH);
}

/**
 * @brief 遥控器接受消息处理函数（云端 DP 入口，本地版暂为桩）
 * @param dpid dp点
 * @param p_data 16进制的原数据
 * @param num 数据个数
 */
void colink_rf433_msg_proc(uint8_t dpid, uint8_t *p_data, uint32_t num)
{
    (void)dpid;
    (void)p_data;
    (void)num;
    // TODO: 本地版暂不处理云端下发；接入后在此解析 dp_add/dp_list
    Log_w("rf433 msg_proc stub (cloud not impl)");
}

/**
 * @brief 本地添加按键或者退出配置
 *        通过本地总控按键进入添加模式，再按下退出添加模式返回到检测模式
 * @param ch 进入添加模式时，学习到的遥控器绑定的目标通道(0..MAX_PLUG_OUTLET_NUM-1)；
 *           退出时该参数无意义
 */
void colink_rf433_local_mode_config(uint8_t ch)
{
    // 数量达到上限，不进入添加模式(否则存31条后ln_kv_get读不出,重启丢失整个列表)
    if (sg_remote_list.num >= REMOTE_MAX_NUM) {
        Log_e("list num is full");
        return;
    }

    REMOTE_STAT_E stat = STAT_DEFAULT;
    g_is_add_mode = !g_is_add_mode;
    if (g_is_add_mode) {
        // 学习到的遥控器将绑定到通道 ch
        if (ch >= MAX_PLUG_OUTLET_NUM) {
            Log_e("study ch %d out of range, force 0", ch);
            ch = 0;
        }
        colink_light_set_mode(COLINK_LIGHT_MODE_AP_PAIR);
        sg_remote_local_add_ch = ch;
        Log_i("start add local remote, ch=%d", ch);
        OS_TimerChangePeriod(&sg_remote_add_tm, DETECT_REMOTE_PERIOD); // __add_remote_timer_cb
        sg_remote_cfg.mode = REMOTE_MODE_ADD_LOCAL;
        stat = STAT_PAIRING_LOCAL;
    } else {
        Log_i("exit local remote add..");
        if (OS_TimerIsActive(&sg_remote_add_tm)) {
            OS_TimerStop(&sg_remote_add_tm);
        }
        colink_light_set_conn_state();
        sg_remote_cfg.mode = REMOTE_MODE_DETECT;
        stat = STAT_CANCEL;
    }

    if (sg_remote_list.stat_cb) {
        sg_remote_list.stat_cb(stat);
    }
}

/**
 * @brief 清空遥控器所有存储数据
 * @return 0 成功
 */
int colink_rf433_delete_all_data(void)
{
    // 删除 kv 数据
    __clear_remote_list_msg();

    // 参数初始化
    sg_remote_list.num = 0;

    // 云端上报（本地版为桩）
    __upload_add_remote_addr(REMOTE_CMD_CLEAR, 0);

    if (sg_remote_list.stat_cb) {
        sg_remote_list.stat_cb(STAT_DEV_DELETE); // 移除列表数据
    }

    return 0;
}

/**
 * @brief 上报遥控器列表参数（云端，本地版为桩）
 * @return 0 成功
 */
int colink_rf433_upload_list_data(void)
{
    // TODO: 本地版暂不上报；云端接入后读取 ln_kv 列表并 colinkSendUpdate
    Log_w("rf433 upload_list_data stub (cloud not impl)");
    return 0;
}



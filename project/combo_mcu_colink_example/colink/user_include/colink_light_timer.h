#ifndef COLINK_LIGHT_TIMER_H
#define COLINK_LIGHT_TIMER_H
#include <stdint.h>
#include "colink_light_control.h"   /* usrLightState 等仍被 colink_json_parse.c 通过本头依赖 */
#include "colink_net_proto.h"       /* device_status_t, cJSON */

enum {
    COLINK_LIGHT_TIMER_ONCE,
    COLINK_LIGHT_TIMER_REPEAT,
    COLINK_LIGHT_TIMER_DURATION
};

/**
 * @brief 定时器动作"生效字段"掩码
 *
 * App 下发的定时器 "do" 负载只携带本次需要设置的字段（可能是风扇、灯、或两者部分）。
 * 为避免定时器生效时把未指定的字段错误地覆盖成默认值，这里用掩码记录"do" 中实际
 * 出现的字段。定时器触发时仅应用被置位的字段到 g_device_sta。
 */
typedef enum {
    COLINK_TIMER_F_SWITCH   = (1u << 0),   /* fSwitch */
    COLINK_TIMER_F_MODE     = (1u << 1),   /* fMode */
    COLINK_TIMER_F_SPEED    = (1u << 2),   /* fSpeed */
    COLINK_TIMER_F_ROCK     = (1u << 3),   /* fRock */
    COLINK_TIMER_F_DIR      = (1u << 4),   /* fDirection */
    COLINK_TIMER_L_SWITCH   = (1u << 5),   /* lSwitch */
    COLINK_TIMER_L_TYPE     = (1u << 6),   /* lType */
    COLINK_TIMER_LW_SWITCH  = (1u << 7),   /* lwSwitch */
    COLINK_TIMER_LC_SWITCH  = (1u << 8),   /* lcSwitch */
    COLINK_TIMER_WHITE_BR   = (1u << 9),   /* whiteBr */
    COLINK_TIMER_WHITE_CT   = (1u << 10),  /* whiteCt */
    COLINK_TIMER_COLOR      = (1u << 11),  /* color{r,g,b} */
    COLINK_TIMER_COLOR_BR   = (1u << 12),  /* colorBr */
    COLINK_TIMER_SCENE_TYPE = (1u << 13),  /* sceneType */
    COLINK_TIMER_SCENE_BR   = (1u << 14),  /* 情景亮度 br */
    COLINK_TIMER_SCENE_TF   = (1u << 15),  /* 情景变换模式 tf */
    COLINK_TIMER_SCENE_SP   = (1u << 16),  /* 情景变换速度 sp */
    COLINK_TIMER_FADE_ON    = (1u << 17),  /* fadeOn */
    COLINK_TIMER_FADE_OFF   = (1u << 18),  /* fadeOff */
} colink_timer_present_t;

typedef struct {
    char mid[40];
    uint8_t enable;
    uint8_t type;
    uint8_t period;        /* repeat: bit0~6=星期, bit7=本分钟已触发标记 */
    uint32_t time;         /* repeat: (hour<<8)|min ; once: unix 时间戳 */
    uint32_t present;      /* colink_timer_present_t 掩码，"do" 中实际出现的字段 */
    device_status_t sta;   /* 定时器生效时要套用的设备状态（仅 present 置位的字段有效） */
} colink_light_timer;

int colink_light_tmr_factory_reset(void);
int colink_light_tmr_clear(void);
int colink_light_tmr_save(void);
int colink_light_tmr_insert(colink_light_timer *timer);
void colink_light_parse_time(char *time, colink_light_timer *state);
void colink_light_timer_init(void);

/**
 * @brief 解析 App 下发的 timers 命令并保存到本地
 *
 * 解析 JSON 根对象的 "timers" 数组，逐项解析 mId/enabled/type(兼容 coolkit_timer_type)/
 * do/at，把动作填入 colink_light_timer（fan + light 组合状态），并调用 colink_light_tmr_save()
 * 保存到本地 Flash，使设备重启后定时器可继续生效。
 *
 * @param obj  JSON 根对象（应含 "timers" 数组）
 * @return 0 成功
 */
int colink_light_set_timers(cJSON *obj);

/**
 * @brief 解析定时器 "do" 负载，填充动作状态与字段掩码
 *
 * 将 App 下发的 "do" 对象（风扇 + 灯光字段）解析进 timer->sta，
 * 并用 timer->present 记录哪些字段在 JSON 中真实出现，供触发时精确套用。
 *
 * @param do_obj "do" 对应的 cJSON 对象（可能为 NULL，此时不设置任何字段）
 * @param timer  定时器结构（输出，present/sta 会被覆盖）
 */
void colink_json_parse_timer_action(cJSON *do_obj, colink_light_timer *timer);

/**
 * @brief 定时器生效：将动作套用到 g_device_sta 并同步到 MCU 与云端
 *
 * 仅套用 timer->present 中置位的字段，避免覆盖未指定的状态；
 * 套用后与旧状态对比，将变化下发 MCU（SET_REQ），并上报云端（colinkSendUpdate + LAN mdns）。
 *
 * @param timer 定时器结构
 */
void colink_apply_timer_action(const colink_light_timer *timer);

#endif

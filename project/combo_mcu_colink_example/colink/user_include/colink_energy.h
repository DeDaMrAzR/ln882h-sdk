#ifndef __COLINK_ENERGY_H__
#define __COLINK_ENERGY_H__

#include "osal/osal.h"
#include <stdint.h>

#define COLINK_ENERGY_CF_PIN        14
#define COLINK_ENERGY_CF1_PIN       15
#define COLINK_ENERGY_SEL_PIN       16

enum {
    COLINK_ENERGY_MSG_UPDATE = 0,
    COLINK_ENERGY_MSG_STORE_DAYKWH,
    COLINK_ENERGY_MSG_STORE_FORCE,
    COLINK_ENERGY_MSG_HISTORY_CHECK_UPD,
    COLINK_ENERGY_MSG_HISTORY_RESET,

    COLINK_ENERGY_MSG_MAX
};

enum {
    COLINK_ENERGY_HOSTORY_H100DAYS = 100,
    COLINK_ENERGY_HOSTORY_H186DAYS = 186,

    COLINK_ENERGY_HOSTORY_MAX,
};

enum {
    COLINK_ENERGY_ALARM_PV_MIN = 1ul << 0,
    COLINK_ENERGY_ALARM_PV_MAX = 1ul << 1,
    COLINK_ENERGY_ALARM_CV_MIN = 1ul << 2,
    COLINK_ENERGY_ALARM_CV_MAX = 1ul << 3,
    COLINK_ENERGY_ALARM_VV_MIN = 1ul << 4,
    COLINK_ENERGY_ALARM_VV_MAX = 1ul << 5,
};

enum {
    COLINK_ENERGY_ALARM_THD_H = 0,
    COLINK_ENERGY_ALARM_THD_L,
    COLINK_ENERGY_ALARM_MAX,
    COLINK_ENERGY_ALARM_MIN,
};


typedef struct {
    uint8_t alarm_type;
    float alarm_pv[2];
    float alarm_vv[2];
    float alarm_cv[2];
} colink_energy_alarm_t;

typedef struct {
    float p_val;//单位W
    float v_val;//单位V
    float c_val;//单位A
} colink_energy_info_t;


typedef struct {
    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;

    uint32_t tmr_tick;
    uint32_t ui_active_start;
    int      ui_active;
    int      ui_active_change;

    uint16_t alarm_trigger;
    colink_energy_alarm_t alarm;
    colink_energy_info_t  info;

    uint32_t flash_upd_tmr;
    uint32_t flash_force_upd_flag;
    uint8_t  flash_history_upd_state;
    uint8_t  flash_history_check;

    uint8_t  record_en;
    uint32_t record_start_time;
    float    record_energy;//单位Wh

    uint64_t accrue_power;
    uint32_t day_work_time;//单位s
    float    day_energy;//单位Wh
} colink_energy_env_t;


colink_energy_env_t* get_colink_energy_handle(void);
void colink_energy_msg_send(uint16_t msg_id, void *msg, uint16_t length);
int colink_energy_get_history_Kwh(uint8_t type, char **data);
int colink_energy_history_reset(void);
void colink_energy_reset_alarm(void);
void colink_energy_init(void);

#endif


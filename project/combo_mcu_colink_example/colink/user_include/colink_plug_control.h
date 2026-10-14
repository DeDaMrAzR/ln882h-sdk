#ifndef COLINK_PLUG_CONTROL_H
#define COLINK_PLUG_CONTROL_H

#include "osal/osal.h"
#include <stdint.h>

#include "colink_user_config.h"


#define MAX_PLUG_MUTEX_NUM          (2)

enum {
    PLUG_ALARM_MASK_PV = 1ul << 0,
    PLUG_ALARM_MASK_VV = 1ul << 1,
    PLUG_ALARM_MASK_CV = 1ul << 2,
};

enum {
    COLINK_PLUG_MSG_ONOFF = 0,
    COLINK_PLUG_MSG_ALARM,
    COLINK_PLUG_MSG_UPD_DST,
    COLINK_PLUG_BUTTON_PRESS,
    //COLINK_PLUG_REMOTE_CONTROL,
    COLINK_PLUG_MSG_MAX,
};

enum {
    COLINK_PLUG_STARTUP_OFF = 0,
    COLINK_PLUG_STARTUP_ON,
    COLINK_PLUG_STARTUP_STAY,
    COLINK_PLUG_STARTUP_UNKOWN,
};

enum {
    COLINK_PLUG_TRIGGER_NULL = 0,

    COLINK_PLUG_TRIGGER_KEY = 2,

    COLINK_PLUG_TRIGGER_STARTUP = 6,
    COLINK_PLUG_TRIGGER_PLUSES,

    COLINK_PLUG_TRIGGER_TIMER = 9,
    COLINK_PLUG_TRIGGER_NET,
    COLINK_PLUG_TRIGGER_LAN,

    COLINK_PLUG_TRIGGER_ALARM_THD_H = 24,
    COLINK_PLUG_TRIGGER_ALARM_THD_L,
    COLINK_PLUG_TRIGGER_ALARM_MAX,
    COLINK_PLUG_TRIGGER_ALARM_MIN,

    COLINK_PLUG_TRIGGER_TYPE_MAX,
};

enum {
    COLINK_PLUG_OPR_OFF = 0,
    COLINK_PLUG_OPR_ON,
    COLINK_PLUG_OPR_TOGGLE,

    COLINK_PLUG_OPR_MAX,
};

typedef struct {
    uint8_t ch;
    uint8_t op;
} usrPlugCtlEvt;

typedef struct {
    uint8_t on_off;
    uint8_t startup;
    uint8_t pluse_en;
    uint8_t pluse_switch;
    uint32_t pluse_width;
    uint32_t pluse_start;
} usrPlugState;

typedef struct {
    uint8_t num;
    uint8_t ch[MAX_PLUG_OUTLET_NUM];
} usrPlugMutex;

typedef struct {
    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;
    OS_Timer_t timer_key;
    uint32_t timer_count;

    uint8_t max_outlet;
    uint16_t plug_trg_type;
    uint8_t plug_old_sta[MAX_PLUG_OUTLET_NUM];
    usrPlugMutex lock[MAX_PLUG_MUTEX_NUM];
    usrPlugState state[MAX_PLUG_OUTLET_NUM];

    int (*plug_has_open)(void);
} COLINK_PLUG_DRIVER_ADAPTER;


COLINK_PLUG_DRIVER_ADAPTER *colink_plug_get_info(void);
void colink_plug_msg_send(uint16_t msg_id, void *msg, uint16_t length);
void colink_plug_control_init(void);

#endif

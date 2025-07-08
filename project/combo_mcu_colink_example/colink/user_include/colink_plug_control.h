#ifndef COLINK_PLUG_CONTROL_H
#define COLINK_PLUG_CONTROL_H

#include "osal/osal.h"
#include <stdint.h>


#define MAX_PLUG_OUTLET_NUM        4

enum {
    COLINK_PLUG_MSG_UPDATE = 0,
    COLINK_PLUG_MSG_ALARM,
    COLINK_PLUG_MSG_2,
    COLINK_PLUG_MSG_3,
};

enum {
    COLINK_PLUG_STARTUP_OFF = 0,
    COLINK_PLUG_STARTUP_ON,
    COLINK_PLUG_STARTUP_STAY,
    COLINK_PLUG_STARTUP_UNKOWN,
};

typedef struct {
    uint8_t on_off;
    uint8_t startup;
    uint8_t pluse_en;
    uint8_t pluse_switch;
    uint32_t pluse_width;
    uint32_t pluse_start;
} usrPlugState;

enum {
    PLUG_ALARM_MASK_PV = 1ul << 0,
    PLUG_ALARM_MASK_VV = 1ul << 1,
    PLUG_ALARM_MASK_CV = 1ul << 2,
};

typedef struct {
    int alarm_type;
    int alarm_pv;
    int alarm_vv;
    int alarm_cv;
} plug_alarm_cfg_t;

typedef struct {
    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;
    uint8_t max_outlet;
    usrPlugState state[MAX_PLUG_OUTLET_NUM];
    plug_alarm_cfg_t alarm_cfg;
} COLINK_PLUG_DRIVER_ADAPTER;


COLINK_PLUG_DRIVER_ADAPTER *colink_plug_get_info(void);
void colink_light_msg_send(uint16_t msg_id, void *msg, uint16_t length);
void colink_plug_control_init(void);

#endif

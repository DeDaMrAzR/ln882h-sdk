#ifndef COLINK_POWER_STRIP_H
#define COLINK_POWER_STRIP_H

#include <stdint.h>

#define MAX_PLUG_NUM        4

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
    int pluse_width;
} usrPlugState;

typedef struct {
    int alarm_type;
    int alarm_pv;
    int alarm_vv;
    int alarm_cv;
} alarm_cfg_t;

typedef struct {
    uint8_t max_outlet;
    usrPlugState state[MAX_PLUG_NUM];
    alarm_cfg_t alarm_cfg;
} usr_plug_info_t;


usr_plug_info_t *colink_plug_get_info(void);
int colink_plug_init(void);

#endif

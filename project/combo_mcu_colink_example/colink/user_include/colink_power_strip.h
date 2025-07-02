#ifndef COLINK_POWER_STRIP_H
#define COLINK_POWER_STRIP_H

#include <stdint.h>

#define MAX_PLUG_NUM        4

enum {
    COLINK_PLUG_STARTUP_ON = 0,
    COLINK_PLUG_STARTUP_OFF,
    COLINK_PLUG_STARTUP_STAY,
    COLINK_PLUG_STARTUP_UNKOWN,
};

typedef struct {
    uint16_t max_outlet;
    uint8_t on_off[MAX_PLUG_NUM];
} usrPlugState;


typedef struct {
    uint16_t max_outlet;
    uint8_t status[MAX_PLUG_NUM];
} plug_startup_cfg;


#endif

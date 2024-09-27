#ifndef COLINK_LIGHT_CONTROL_H
#define COLINK_LIGHT_CONTROL_H

#include "coolkit_light.h"


typedef struct {
    uint8_t on_off;
    uint8_t mode;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t cw;
    uint8_t br;
    uint8_t tf;
    uint8_t sp;
} UsrLightState;

int colink_light_update(void);
int colink_light_control_init(void);

#endif


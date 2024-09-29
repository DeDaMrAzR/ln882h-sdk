#ifndef COLINK_LIGHT_CONTROL_H
#define COLINK_LIGHT_CONTROL_H

#include "coolkit_light.h"

enum {
    COLINK_LIGHT_MSG_UPDATE,
    COLINK_LIGHT_MSG_MAX
};

LightState *colink_light_get_state(void);
void colink_light_msg_send(uint16_t msg_id, void *msg, uint16_t length);
int colink_light_control_init(void);

#endif


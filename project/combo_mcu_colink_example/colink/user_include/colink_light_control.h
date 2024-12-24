#ifndef COLINK_LIGHT_CONTROL_H
#define COLINK_LIGHT_CONTROL_H

#include "coolkit_light.h"

enum {
    COLINK_LIGHT_MSG_UPDATE = 0,
    COLINK_LIGHT_MSG_RHYTHM_IDENTIFY,
    COLINK_LIGHT_MSG_RHYTHM,
    COLINK_LIGHT_MSG_BLE_PAIR,
    COLINK_LIGHT_MSG_AP_PAIR,
    COLINK_LIGHT_MSG_PAIR_FAIL,
    COLINK_LIGHT_MSG_PAIR_SUCCESS,
    COLINK_LIGHT_MSG_WIFI_CONN,
    COLINK_LIGHT_MSG_CLOUD_CONN,

    COLINK_LIGHT_MSG_UPDATE_START,
    COLINK_LIGHT_MSG_UPDATE_STOP,
    COLINK_LIGHT_MSG_UPDATE_FINISH,

    COLINK_LIGHT_MSG_FACTORY_ENTER,
    COLINK_LIGHT_MSG_FACTORY_PROCESS1_AND_AGE,
    COLINK_LIGHT_MSG_FACTORY_AGE_CONTINUE,
    COLINK_LIGHT_MSG_FACTORY_PROCESS2,
    COLINK_LIGHT_MSG_FACTORY_RSSI_LOW,
    /*COLINK_LIGHT_MSG_FACTORY_AGE_STEP1,
    COLINK_LIGHT_MSG_FACTORY_AGE_STEP2,
    COLINK_LIGHT_MSG_FACTORY_AGE_STEP3,
    COLINK_LIGHT_MSG_FACTORY_AGE_FINISH,*/

    COLINK_LIGHT_MSG_MAX
};

enum {
    COLINK_LIGHT_STARTUP_ON = 0,
    COLINK_LIGHT_STARTUP_OFF,
    COLINK_LIGHT_STARTUP_STAY,
    COLINK_LIGHT_STARTUP_TOGGLE,
    COLINK_LIGHT_STARTUP_UNKOWN,
};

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
} usrLightState;

typedef struct {
    uint32_t token;
    uint8_t rid;
    uint16_t cd[4];
} usrRhythmState;

void colink_light_state_hton(usrLightState *src, LightState *dst);
void colink_light_state_ntoh(LightState *src, usrLightState *dst);

LightState *colink_light_get_state(void);
void colink_light_msg_send(uint16_t msg_id, void *msg, uint16_t length);
int colink_light_control_init(void);

#endif


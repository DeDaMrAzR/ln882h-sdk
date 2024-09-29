#ifndef COLINK_LIGHT_TIMER_H
#define COLINK_LIGHT_TIMER_H
#include <stdint.h>
#include "colink_light_control.h"
enum {
    COLINK_LIGHT_TIMER_ONCE,
    COLINK_LIGHT_TIMER_REPEAT,
    COLINK_LIGHT_TIMER_DURATION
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
} timerLightState;

typedef struct {
    char mid[40];
    uint8_t enable;
    uint8_t type;
    uint8_t period;
    uint32_t time;
    timerLightState light;
} colink_light_timer;

int colink_light_tmr_factory_reset(void);
int colink_light_tmr_clear(void);
int colink_light_tmr_save(void);
int colink_light_tmr_insert(colink_light_timer *timer);
void colink_light_parse_time(char *time, colink_light_timer *state);
void colink_light_state_hton(timerLightState *src, LightState *dst);
void colink_light_state_ntoh(LightState *src, timerLightState *dst);
void colink_light_timer_init(void);

#endif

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
    char mid[40];
    uint8_t enable;
    uint8_t type;
    uint8_t period;
    uint32_t time;
    usrLightState light;
} colink_light_timer;

int colink_light_tmr_factory_reset(void);
int colink_light_tmr_clear(void);
int colink_light_tmr_save(void);
int colink_light_tmr_insert(colink_light_timer *timer);
void colink_light_parse_time(char *time, colink_light_timer *state);
void colink_light_timer_init(void);

#endif

#ifndef __COLINK_ENERGY_H__
#define __COLINK_ENERGY_H__

#include "osal/osal.h"
#include <stdint.h>

#define COLINK_ENERGY_CF_PIN        14
#define COLINK_ENERGY_CF1_PIN       15
#define COLINK_ENERGY_SEL_PIN       16

enum {
    COLINK_ENERGY_MSG_UPDATE = 0,
    COLINK_ENERGY_MSG_1,
    COLINK_ENERGY_MSG_2,
    COLINK_ENERGY_MSG_3,

    COLINK_ENERGY_MSG_MAX
};

typedef struct {

    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;
    uint32_t tmr_tick;
    double everyday_consum;
    uint8_t  record_en;
    uint32_t record_start_time;
    double record_consum;
} colink_energy_env_t;


colink_energy_env_t* get_colink_energy_handle(void);
void colink_energy_init(void);

#endif


#ifndef __COLINK_ENERGY_H__
#define __COLINK_ENERGY_H__

#include "osal/osal.h"
#include <stdint.h>

#define COLINK_ENERGY_CF_PIN        14
#define COLINK_ENERGY_CF1_PIN       15
#define COLINK_ENERGY_SEL_PIN       16

enum {
    COLINK_ENERGY_MSG_UPDATE = 0,
    COLINK_ENERGY_MSG_STORE_DAYKWH,
    COLINK_ENERGY_MSG_2,
    COLINK_ENERGY_MSG_3,

    COLINK_ENERGY_MSG_MAX
};

enum {
    COLINK_ENERGY_HOSTORY_H100DAYS = 100,
    COLINK_ENERGY_HOSTORY_H186DAYS = 186,

    COLINK_ENERGY_HOSTORY_MAX,
};


typedef struct {

    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;
    uint32_t tmr_tick;
    uint32_t flash_upd_tmr;
    uint32_t flash_force_upd_flag;
    uint8_t  flash_history_upd_state;
    uint8_t  record_en;
    uint32_t record_start_time;
    float record_consum;
    float day_consum;
} colink_energy_env_t;


colink_energy_env_t* get_colink_energy_handle(void);
int colink_get_history_Kwh(uint8_t type, char **data);
void colink_energy_init(void);

#endif


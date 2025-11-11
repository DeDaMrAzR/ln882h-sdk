#ifndef COLINK_REMOTE_CONTROL_H
#define COLINK_REMOTE_CONTROL_H

#include "osal/osal.h"
#include <stdint.h>

#define COLINK_REMOTE_SCAN_DATA_QUE     32
#define COLINK_REMOTE_DEV_MAX           32

enum {
    COLINK_REMOTE_MSG_STUDY = 0,
    COLINK_REMOTE_MSG_SCAN_RPT,
    COLINK_REMOTE_MSG_IND_APP,

    COLINK_REMOTE_MSG_MAX,
};

enum {
    COLINK_REMOTE_CTL_OFF = 0,
    COLINK_REMOTE_CTL_ON,
    COLINK_REMOTE_CTL_TOGGLE,

    COLINK_REMOTE_CTL_MAX,
};

typedef struct {
    uint8_t en;
    uint8_t loc_ch;
    uint8_t rem_ch;
    uint8_t unused;
    uint32_t addr;
} remote_dev_t;

typedef struct {
    uint8_t ch;
    uint8_t op;
    //uint16_t delay;
    //uint32_t tick;
} remote_delay_cfg_t;


typedef struct {
    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;
    OS_Timer_t delay_timer;
    remote_delay_cfg_t delay_cfg;
    uint8_t remote_dev_num;
    remote_dev_t remote[COLINK_REMOTE_DEV_MAX];

    uint8_t study_ch;
    uint16_t scam_data_count;

} COLINK_REMOTE_DRIVER_ADAPTER;

void colink_remote_control_init(void);

COLINK_REMOTE_DRIVER_ADAPTER *colink_remote_get_info(void);
void colink_remote_msg_send(uint16_t msg_id, void *msg, uint16_t length);
void colink_remote_control_init(void);

#endif

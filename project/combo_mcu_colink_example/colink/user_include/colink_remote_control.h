#ifndef COLINK_REMOTE_CONTROL_H
#define COLINK_REMOTE_CONTROL_H

#include "osal/osal.h"
#include <stdint.h>

enum {
    COLINK_REMOTE_MSG_SCAN_RPT = 0,

    COLINK_REMOTE_MSG_MAX,
};

typedef struct {
    OS_Thread_t thread;
    OS_Queue_t queue;
    OS_Timer_t timer;

} COLINK_REMOTE_DRIVER_ADAPTER;

void colink_remote_control_init(void);

COLINK_REMOTE_DRIVER_ADAPTER *colink_remote_get_info(void);


#endif

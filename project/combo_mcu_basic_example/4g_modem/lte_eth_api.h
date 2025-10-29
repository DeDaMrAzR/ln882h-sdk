/**
 * @file lte_eth_api.h
 * @author BSP Team.
 * @brief 
 * @version 0.1
 * @date 2025-10-10
 * 
 * Copyright (c) 2025 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */
#ifndef _LTE_PHONE_API_H_
#define _LTE_PHONE_API_H_

#include "ln882h.h"
#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"

enum {
    PHONE_POWEROFF = 0,
    PHONE_OFFLINE,
    PHONE_STANDBY,
    PHONE_DIALING,
    PHONE_ALERTING,
    PHONE_ACTIVE,
    PHONE_INCOMING,
};

enum {
    LTE_NET_UNREG  = 0,
    LTE_NET_REG,
};

enum {
    LTE_NET_UNBIND = 0,
    LTE_NET_BIND,
};
uint8_t getLteNetworkStatus(void);
void    lte_eth_start(void);

#endif /*_LTE_PHONE_API_H_*/

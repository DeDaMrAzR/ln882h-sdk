#ifndef COLINK_LIGHT_CONTROL_H
#define COLINK_LIGHT_CONTROL_H

#include "hal/hal_gpio.h"


#define COLINK_NET_LED_PORT         (GPIOA_BASE)
#define COLINK_NET_LED_PIN          (GPIO_PIN_6)

enum {
    COLINK_LIGHT_MODE_NORMAL = 0,
    COLINK_LIGHT_MODE_NO_WIFI,
    COLINK_LIGHT_MODE_NO_SERVER,
    COLINK_LIGHT_MODE_UNREGISTER,
    COLINK_LIGHT_MODE_UPGRADE,
    COLINK_LIGHT_MODE_BLE_PAIR,
    COLINK_LIGHT_MODE_AP_PAIR,
    COLINK_LIGHT_MODE_FACTORY,
    COLINK_LIGHT_MODE_MAX,
};


int colink_light_set_mode(unsigned char mode);
int colink_light_control_init(void);

#endif


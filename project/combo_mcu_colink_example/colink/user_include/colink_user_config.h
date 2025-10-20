#ifndef COLINK_USER_CONFIG_H
#define COLINK_USER_CONFIG_H

#include "hal/hal_gpio.h"


#define COLINK_NET_LED_PORT         (GPIOA_BASE)
#define COLINK_NET_LED_PIN          (GPIO_PIN_10)

#define COLINK_KEY_PORT             (GPIOA_BASE)
#define COLINK_KEY_PIN              (GPIO_PIN_2)

#define COLINK_CF_PIN               (6)//PA6
#define COLINK_CF1_PIN              (7)//PA7
#define COLINK_SEL_PIN              (4)//PA4

#define COLINK_SWITCH1_PORT         (GPIOA_BASE)
#define COLINK_SWITCH1_PIN          (GPIO_PIN_2)

#define COLINK_SWITCH2_PORT         (GPIOA_BASE)
#define COLINK_SWITCH2_PIN          (GPIO_PIN_2)

#define COLINK_SWITCH3_PORT         (GPIOA_BASE)
#define COLINK_SWITCH3_PIN          (GPIO_PIN_2)

#define COLINK_SWITCH4_PORT         (GPIOA_BASE)
#define COLINK_SWITCH4_PIN          (GPIO_PIN_2)


#define COLINK_RELAY1_PORT          (GPIOA_BASE)
#define COLINK_RELAY1_PIN           (GPIO_PIN_5)

#define COLINK_RELAY2_PORT          (GPIOA_BASE)
#define COLINK_RELAY2_PIN           (GPIO_PIN_2)

#define COLINK_RELAY3_PORT          (GPIOA_BASE)
#define COLINK_RELAY3_PIN           (GPIO_PIN_2)

#define COLINK_RELAY4_PORT          (GPIOA_BASE)
#define COLINK_RELAY4_PIN           (GPIO_PIN_2)


enum {
    COLINK_PIN_TYPE_KEY = 0,
    COLINK_PIN_TYPE_LED,
    COLINK_PIN_TYPE_SEL,
    COLINK_PIN_TYPE_CF1,
    COLINK_PIN_TYPE_CF,
    COLINK_PIN_TYPE_MAX
};

enum {
    COLINK_DEV_TYPE_MPS = 0,
    COLINK_DEV_TYPE_PS
};

enum {
    COLINK_PORT_GPIOA = 0,
    COLINK_PORT_GPIOB
};

typedef struct {
    uint8_t en;
    uint8_t port;
    uint8_t pin;
} pio_cfg_t;

typedef struct colink_usr_config_t {
    uint8_t type;
    uint8_t has;
    uint8_t switch_num;
    uint8_t relay_num;
    pio_cfg_t com[COLINK_PIN_TYPE_MAX];
    pio_cfg_t s_switch[4];
    pio_cfg_t relay[4];
} colink_usr_config;

colink_usr_config * get_colink_usr_cfg(void);

int colink_usr_cfg_init(void);
#endif

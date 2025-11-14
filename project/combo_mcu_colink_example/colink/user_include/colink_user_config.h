#ifndef COLINK_USER_CONFIG_H
#define COLINK_USER_CONFIG_H

#include "hal/hal_gpio.h"
#include "global.h"


enum {
    int_type_pair_onoff_count = 0,
    int_type_pair_timeout,
    int_type_current_cw,
    int_type_current_rgb,
    int_type_white_balance_r,
    int_type_white_balance_g,
    int_type_white_balance_b,
    int_type_low_br,
    int_type_max_br_cw,
    int_type_max_br_rgb,
    int_type_power_cw,
    int_type_power_rgb,
    int_type_change_time,
    int_type_slowly_on_time,
    int_type_slowly_off_time,
    int_type_max
};


typedef struct {
    uint32_t    port;
    gpio_pin_t  pin;
} gpio_config_t;

typedef struct  {
    uint32_t freq;
    gpio_config_t pio;
} colink_pwm_cfg_t;

typedef struct {
    gpio_config_t scl;
    gpio_config_t sda;
} colink_iic_cfg_t;

typedef struct colink_usr_config_t {
    uint8_t driver_mode;
    uint8_t output_chl[DEVICE_CHANNEL_NUM_MAX];
    colink_pwm_cfg_t pwm_cfg[DEVICE_CHANNEL_NUM_MAX];
    PwmFreq pwm_freq;
    colink_iic_cfg_t iic_cfg;
    int int_cfg[int_type_max];
} colink_usr_config;

colink_usr_config * get_colink_usr_cfg(void);



uint8_t gpio_to_pin_num(gpio_config_t *pio_cfg);
int colink_usr_cfg_init(void);
#endif

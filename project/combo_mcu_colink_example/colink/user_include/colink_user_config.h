#ifndef COLINK_USER_CONFIG_H
#define COLINK_USER_CONFIG_H

#include "hal/hal_gpio.h"

#define MAX_PLUG_OUTLET_NUM         (4)


#define COLINK_LED_PORT             (GPIOA_BASE)
#define COLINK_LED_PIN              (GPIO_PIN_6)

#define COLINK_KEY_PORT             (GPIOA_BASE)
#define COLINK_KEY_PIN              (GPIO_PIN_10)

#define COLINK_CF_PORT              (GPIOA_BASE)
#define COLINK_CF_PIN               (GPIO_PIN_6)

#define COLINK_CF1_PORT             (GPIOA_BASE)
#define COLINK_CF1_PIN              (GPIO_PIN_7)

#define COLINK_SEL_PORT             (GPIOA_BASE)
#define COLINK_SEL_PIN              (GPIO_PIN_4)

#define COLINK_SW1_PORT             (GPIOA_BASE)
#define COLINK_SW1_PIN              (GPIO_PIN_2)

#define COLINK_SW2_PORT             (GPIOA_BASE)
#define COLINK_SW2_PIN              (GPIO_PIN_2)

#define COLINK_SW3_PORT             (GPIOA_BASE)
#define COLINK_SW3_PIN              (GPIO_PIN_2)

#define COLINK_SW4_PORT             (GPIOA_BASE)
#define COLINK_SW4_PIN              (GPIO_PIN_2)

#define COLINK_RELAY1_PORT          (GPIOA_BASE)
#define COLINK_RELAY1_PIN           (GPIO_PIN_4)

#define COLINK_RELAY2_PORT          (GPIOA_BASE)
#define COLINK_RELAY2_PIN           (GPIO_PIN_2)

#define COLINK_RELAY3_PORT          (GPIOA_BASE)
#define COLINK_RELAY3_PIN           (GPIO_PIN_2)

#define COLINK_RELAY4_PORT          (GPIOA_BASE)
#define COLINK_RELAY4_PIN           (GPIO_PIN_2)

#define COLINK_PIO_EN_MASK          (1<<0)
#define COLINK_PIO_ACT_LVL_MASK     (1<<1)


enum {
    COLINK_MPS_PIN_CF,
    COLINK_MPS_PIN_CF1,
    COLINK_MPS_PIN_SEL,
    COLINK_MPS_PIN_MAX
};

enum {
    COLINK_DEV_TYPE_UNKNOWN = 0,
    COLINK_DEV_TYPE_MPS,
    COLINK_DEV_TYPE_PS,
    COLINK_DEV_TYPE_SW_ONOFF,
    COLINK_DEV_TYPE_GW,
};

enum {
    COLINK_KEY_ROCKER_TOGGLE = 0, // 船型按键，电平反转控制
    COLINK_KEY_BUTTON, // 普通按键
    COLINK_KEY_ROCKER, // 船型按键，电平控制
    COLINK_KEY_TOUCH, // 触摸按键
};

enum {
    COLINK_LED_MODE_MUX = 0,
    COLINK_LED_MODE_OFF,
    COLINK_LED_MODE_ON
};

enum {
    COLINK_REMOTE_TYPE_BLE = 0,
    COLINK_REMOTE_TYPE_RF433,
};

typedef struct {
    uint32_t    port;
    gpio_pin_t  pin;
} gpio_config_t;

typedef struct colink_usr_config_t {
    uint8_t type;
    //uint8_t has;
    uint8_t dev_rst_pwr_on_cnt;
    uint8_t key_en;
    uint8_t key_act_lvl;
    uint8_t led_en;
    uint8_t led_act_lvl;
    uint8_t led_mode;
    uint8_t backlight_en;
    uint8_t bkl_act_lvl;

    uint8_t switch_num;
    uint8_t sw_act_lvl;
    uint8_t btn_type;
    uint8_t mutli_click_count;
    uint16_t click_timeout;
    uint16_t long_press_tm;

    uint8_t relay_num;
    uint8_t relay_act_lvl;
    uint8_t remote_ctl_type;
    uint16_t ble_scan_intv;
    uint16_t ble_scan_wnd;
    uint16_t rf433_freq;

    gpio_config_t rf433;
    gpio_config_t key;
    gpio_config_t led;
    gpio_config_t backlight;
    gpio_config_t mps[COLINK_MPS_PIN_MAX];
    gpio_config_t sw[MAX_PLUG_OUTLET_NUM];
    gpio_config_t relay[MAX_PLUG_OUTLET_NUM];
} colink_usr_config;

colink_usr_config * get_colink_usr_cfg(void);


/* 用户配置控制选项
**
* COLINK_DEV_TYPE_UNKNOWN，依赖于外部配置文件
* COLINK_DEV_TYPE_MPS，计量插座
* COLINK_DEV_TYPE_PS，不计量插座，通断器等
*/
#define COLINK_USR_CFG_DEV_TYPE      (COLINK_DEV_TYPE_PS)

#define COLINK_HW_SWITCH_NUM         (0)
#define COLINK_HW_RELAY_NUM          (1)

uint8_t gpio_to_pin_num(gpio_config_t *pio_cfg);
void colink_set_pio_func_en(uint8_t en, uint8_t act_lvl, gpio_config_t *pio_cfg);
int colink_usr_cfg_init(void);
#endif

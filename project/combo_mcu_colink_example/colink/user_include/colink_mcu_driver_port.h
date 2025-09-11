/**
 * @file style.c
 *
 * Show C source code style.
 * This is detail description of style.c.
 *
 * @author wason.wang
 * @date 2018.06.19
 * @copyright
 * Copyright (C) 2013-2014 ITEAD Intelligent Systems Co., Ltd. \n
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 */

#ifndef __COLINK_MCU_DRIVER_PORT_H__
#define __COLINK_MCU_DRIVER_PORT_H__

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>
#include "ln_types.h"
#include "hal/hal_gpio.h"
#include "colink_define.h"
#include "usr_ctrl.h"

enum {
    POWERON_SWITCH_RESET 	= 0,
    POWERON_SWITCH_ON,
};

typedef struct  {
    int led_online;
    int dst_mode; //夏令时模式
    int dst_offset; //夏令时偏移，单位分钟
    uint32_t dst_next; //夏令时偏移，单位分钟
    int dst_next_offset; //夏令时偏移，单位分钟
    int time_zone; //时区偏移，单位分钟
} mcu_usr_config_t;

typedef struct  {
    uint8_t state;
    uint8_t switch_count;
    uint8_t hold_tmr_count;
} mcu_switch_sta_t;

typedef struct
{
    uint32_t timep;
    int check_reset_result;
    int wifi_match_en;
    mcu_usr_config_t cfg;
    uint32_t dst_delay_query; //查询下一次夏令时的时间
    mcu_switch_sta_t switch_sta[MAX_PLUG_OUTLET_NUM];

    //int net_led_sta;

    int usr_led_en;
    int usr_led_sta;

    void (*init)(void);
    void (*switch_on)(void);
    void (*switch_off)(void);
    void (*key_gpio_init)(void);

    void (*usr_indicate_led_on)(void);
    void (*usr_indicate_led_off)(void);
    void (*ap_indicate_led_on)(void);
    void (*ap_indicate_led_off)(void);

    void (*reset)(void);
    void (*reset_usr_config)(void);
    void (*reset_factory)(void);
    void (*updat_timep)(char* _time);
    uint32_t (*utc_to_timep)(char* _time);
    uint32_t (*get_timep)(void);

    bool (*check_reset)(const uint8_t _time);
}COLINK_MCU_DRIVER_ADAPTER;


/**
 * Small lamp status macro definition.
 */
#define SWITCH_ON       (0x1)
#define SWITCH_OFF      (0x0)

//#define COLINK_SWITCH_PORT          (GPIOB_BASE)
//#define COLINK_SWITCH_PIN           (GPIO_PIN_3)

//#define COLINK_USR_LED_PORT         (GPIOA_BASE)
//#define COLINK_USR_LED_PIN          (GPIO_PIN_5)


extern COLINK_MCU_DRIVER_ADAPTER* get_colink_mcu_handle(void);

static void ln_usr_indicate_led_on(void);
static void ln_usr_indicate_led_off(void);
static void ln_ap_indicate_led_on(void);
static void ln_ap_indicate_led_off(void);

#endif


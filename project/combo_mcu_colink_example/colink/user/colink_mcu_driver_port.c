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

#include "colink_mcu_driver_port.h"
#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"
#include "json/cJSON.h"
#include "colink_sysadapter.h"
#include "colink_profile.h"
#include "colink_type.h"
#include "colink_global.h"
#include "colink_network.h"
#include "colink_plug_control.h"
#include "colink_port.h"
#include "colink_wifi_driver_port.h"
#include "colink_upgrade.h"
#include "colink_factory_test.h"

#include "usr_ctrl.h"

#include "hal/hal_misc.h"
#include "ln_kv_api.h"

#define MATCH_MODE_CHANGE_THLD_TIMES        4
#define SHORT_PRESS_TIMEOUT_COUNT           7
#define MATCH_MODE_SWOTCH_CHANGETIMES       9

int g_match_change_thed_times = MATCH_MODE_CHANGE_THLD_TIMES;

#define COLINK_KEY_PORT             (GPIOA_BASE)
#define COLINK_KEY_PIN              (GPIO_PIN_10)

#ifdef COLINK_DEVICE_TYPE_SWITCH_EN
typedef struct {
    uint32_t    port;
    gpio_pin_t  pin;
} gpio_config_t;

static gpio_config_t g_outlet_switch_config[] = {
    {GPIOA_BASE,    GPIO_PIN_5},        //control mod
    //{GPIOB_BASE,    GPIO_PIN_3},        //ble connect
    //{GPIOB_BASE,    GPIO_PIN_6},        //control mod control
};

#define OUTLET_SWITCH_KEY_NUM         (sizeof(g_outlet_switch_config)/sizeof(g_outlet_switch_config[0]))
#endif

static void ln_mcu_init(void);
static void ln_switch_on(void);
static void ln_switch_off(void);
static void ln_reset_factory(void);
static void ln_reset_usr_config(void);
static void ln_reset(void);
static void ln_update_timep(char* _time);
static uint32_t ln_get_timep(void);
static uint32_t ln_utc_to_timep(char *time);
static void ln_mcu_key_gpio_init(void);

static bool ln_is_poweron_reset_xtimes(const uint8_t _time);

static COLINK_MCU_DRIVER_ADAPTER s_colinkMcuDrvAdapter = {
    .timep = 0,

    .init = ln_mcu_init,
    .key_gpio_init = ln_mcu_key_gpio_init,

    .usr_indicate_led_on=ln_usr_indicate_led_on,
    .usr_indicate_led_off=ln_usr_indicate_led_off,
    .ap_indicate_led_on=ln_ap_indicate_led_on,
    .ap_indicate_led_off=ln_ap_indicate_led_off,

    .reset = ln_reset,
    .reset_usr_config = ln_reset_usr_config,
    .reset_factory = ln_reset_factory,
    .updat_timep = ln_update_timep,
    .utc_to_timep = ln_utc_to_timep,
    .get_timep = ln_get_timep,

    .check_reset = ln_is_poweron_reset_xtimes,
};

COLINK_MCU_DRIVER_ADAPTER* get_colink_mcu_handle(void)
{
    return &s_colinkMcuDrvAdapter;
}

/**
 * Key scan task timer.
 */
static OS_Timer_t s_poweronSwitchScanTmr;
static OS_Timer_t s_keyScanTmr;
static OS_Timer_t s_ledScanTmr;
static OS_Timer_t s_timepTmr;

/**
 * Lights off the status flag.
 */
//static uint8_t switch_state = SWITCH_OFF;

/*
*
*/
static void ln_usr_indicate_led_on(void)
{
    /*if(s_colinkMcuDrvAdapter.usr_led_en) {
        hal_gpio_pin_reset(COLINK_USR_LED_PORT, COLINK_USR_LED_PIN);
        s_colinkMcuDrvAdapter.usr_led_sta = SWITCH_ON;
    }*/
}

static void ln_usr_indicate_led_off(void)
{
    /*if(s_colinkMcuDrvAdapter.usr_led_en) {
        hal_gpio_pin_set(COLINK_USR_LED_PORT, COLINK_USR_LED_PIN);
        s_colinkMcuDrvAdapter.usr_led_sta = SWITCH_OFF;
    }*/
}

static void ln_ap_indicate_led_on(void)
{
    /*if(s_colinkMcuDrvAdapter.net_led_en) {
        hal_gpio_pin_reset(COLINK_NET_LED_PORT, COLINK_NET_LED_PIN);
        s_colinkMcuDrvAdapter.net_led_sta = SWITCH_ON;
    }*/
}

static void ln_ap_indicate_led_off(void)
{
    /*if(s_colinkMcuDrvAdapter.net_led_en) {
        hal_gpio_pin_set(COLINK_NET_LED_PORT, COLINK_NET_LED_PIN);
        s_colinkMcuDrvAdapter.net_led_sta = SWITCH_OFF;
    }*/
}


/**
 * Turn on the small lamp processing function.
 * Turn on the lights and change the variables that represent the status of the lights.
 * @param [in] void.
 * @return void.
 *
 * @author wason.wang
 * @date 2018.06.19
 */
static void ln_switch_on(void)
{
    //hal_gpio_pin_reset(COLINK_SWITCH_PORT, COLINK_SWITCH_PIN);
    //switch_state = SWITCH_ON;
}

/**
 * Turn off the small lamp processing function.
 * Turn off the lights and change the variables that represent the status of the lights.
 * @param [in] void.
 * @return void.
 *
 * @author wason.wang
 * @date 2018.06.19
 */
static void ln_switch_off(void)
{
    //hal_gpio_pin_set(COLINK_SWITCH_PORT, COLINK_SWITCH_PIN);
}

/**
 * Report the status of the small light to the server.
 * Report the status of the small lamp to the server according to the agreement 
 * of the company.The format is using json.
 *
 * @param [in] switch_flag - Small lamp status parameters.
 * @return void.
 *
 * @author wason.wang
 * @date 2018.06.19
 */
static void switch_update(uint8_t switch_flag)
{
    cJSON* params = NULL;
    char* raw = NULL;

	params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "switch", switch_flag ? "on" : "off");

    raw = cJSON_PrintUnformatted(params);

    if (!raw)
    {
        os_printf("cJSON_PrintUnformatted failed");
        cJSON_Delete(params);
        return;
    }

    colinkSendUpdate(raw); 
    cJSON_Delete(params);
    cJSON_free(raw);
}

static void ln_reset(void)
{
	Log_d("ready to reset!");
	hal_misc_awo_set_srstn_all(0);
}

static void ln_reset_factory(void)
{
    Log_i("LN Reset factory!!");
    ln_kv_del(DEVICE_CONFIG_PARA);

    colink_light_tmr_factory_reset();

    ln_kv_del((const char *)DEVICE_COLINK_PLUG_STATUS);
    ln_kv_del((const char *)DEVICE_COLINK_MENERGY_ALARM);
    ln_kv_del((const char *)DEVICE_COLINK_MCU_CFG);
    colink_energy_history_reset();

    OS_MsDelay(50);

    //reset 
    ln_reset();
}

static void ln_reset_usr_config(void)
{
    //ln_kv_del(DEVICE_CONFIG_PARA);
    Log_i("ln_reset_usr_config");

    colink_light_tmr_factory_reset();

    ln_kv_del((const char *)DEVICE_COLINK_PLUG_STATUS);
    ln_kv_del((const char *)DEVICE_COLINK_MENERGY_ALARM);
    ln_kv_del((const char *)DEVICE_COLINK_MCU_CFG);
    colink_energy_history_reset();
}

#ifdef COLINK_DEVICE_TYPE_SWITCH_EN
static void ln_scan_key_switch_check(void)
{
    COLINK_PLUG_DRIVER_ADAPTER *plug_drv = colink_plug_get_info();
    COLINK_MCU_DRIVER_ADAPTER *mcu_drv = get_colink_mcu_handle();
    uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
    uint8_t key_state = 0;
    bool need_update = false;
    bool need_restore = false;

    memset(on_off_val, 0, MAX_PLUG_OUTLET_NUM+2);
    for(int i=0;i<OUTLET_SWITCH_KEY_NUM;i++) {
        key_state = hal_gpio_pin_read(g_outlet_switch_config[i].port, g_outlet_switch_config[i].pin); /**< Get the level of the button*/
        if(mcu_drv->switch_sta[i].state != key_state) {
            on_off_val[i+2] = !plug_drv->state[i].on_off;
            need_update = true;
            mcu_drv->switch_sta[i].state = key_state;
            mcu_drv->switch_sta[i].switch_count++;
            mcu_drv->switch_sta[i].hold_tmr_count = 0;
            //电平反转次数达到阈值，恢复出厂设置
            if(mcu_drv->switch_sta[i].switch_count > MATCH_MODE_SWOTCH_CHANGETIMES) {
                need_restore = true;
            }
            Log_i("1 sta %d,switch %d,hold%d", mcu_drv->switch_sta[i].state, mcu_drv->switch_sta[i].switch_count, mcu_drv->switch_sta[i].hold_tmr_count);
        } else {
            //检查是否有多次电平翻转
            if(mcu_drv->switch_sta[i].switch_count) {
                mcu_drv->switch_sta[i].hold_tmr_count++;
                if(mcu_drv->switch_sta[i].hold_tmr_count > SHORT_PRESS_TIMEOUT_COUNT) {
                    mcu_drv->switch_sta[i].switch_count = 0;
                    mcu_drv->switch_sta[i].hold_tmr_count = 0;
                }
                Log_i("2 sta %d,switch %d,hold%d", mcu_drv->switch_sta[i].state, mcu_drv->switch_sta[i].switch_count, mcu_drv->switch_sta[i].hold_tmr_count);
            }
        }
    }

    if(need_restore) {
        Log_i("factory reset");
        get_colink_mcu_handle()->reset_factory();

    }
    if(need_update) {
        colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
    }
}
#endif

static void ln_scan_key_tmr_cb(void *arg)
{
    static int32_t _last_key_state = -1;
    static uint32_t count = 0;
    uint32_t key_state = 0;

    if(get_colink_factory_test_handle()->bl0937_verify || get_colink_factory_test_handle()->waterlamp_enable)
    {
        key_state = 0;
        count = 0;
        _last_key_state = -1;
        return ;
    }

#ifdef COLINK_DEVICE_TYPE_SWITCH_EN
    ln_scan_key_switch_check();
#endif

    key_state = hal_gpio_pin_read(COLINK_KEY_PORT, COLINK_KEY_PIN); /**< Get the level of the button*/

    if(-1 == _last_key_state && 0 == key_state)
    {
        return ;
    }

    if(count > 50)
    {
        if (1 == key_state && 0 == _last_key_state) 
        {
            Log_i("long press up");
        }
    }
    else if(count == 50)
    {
        Log_i("long press");
        size_t r_len = 0;
        uint8_t pair_state = 1;

        if(!get_colink_mcu_handle()->wifi_match_en \
                    && !colinkGetUpgradeState() \
                    && !get_colink_wifi_handle()->switch_wifi)
        {
            //ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&pair_state), sizeof(pair_state));
            get_colink_mcu_handle()->reset_factory();
            //OS_MsDelay(50);
            //ln_reset();
        }
        //get_colink_mcu_handle()->reset_factory();
    }
    else
    {
        uint8_t on_off_val[MAX_PLUG_OUTLET_NUM+2] = {0};
        COLINK_PLUG_DRIVER_ADAPTER *plug_drv = colink_plug_get_info();
        if (1 == key_state \
                    && 0 == _last_key_state \
                    && !colinkGetUpgradeState())
        {
            Log_i("short press up");

            if(!plug_drv->plug_has_open()) {
                for(int i=0;i<MAX_PLUG_OUTLET_NUM;i++)
                    on_off_val[i+2] = 1;
            }

            colink_plug_msg_send(COLINK_PLUG_MSG_ONOFF, on_off_val, sizeof(on_off_val));
            if(get_colink_mcu_handle()->wifi_match_en) {
                get_colink_handle()->stop_wifi_match();
            }
            /*if(SWITCH_ON == switch_state)
            {
                Log_i("Switch OFF!");
                //get_colink_mcu_handle()->switch_off();
            }
            else
            {
                Log_i("Switch ON!");
                //get_colink_mcu_handle()->switch_on();
            }

            if (WIFI_MODE_STATION == wifi_current_mode_get() 
                    && DEVICE_MODE_WORK_NORMAL == coLinkGetDeviceMode())
            {
                switch_update(switch_state);
            }*/

        }
    }

    if(0 == key_state)
    {
        count++;
    }
    else
    {
        count = 0;
    }

    _last_key_state = key_state;
}

#if 0
static void ln_scan_led_tmr_cb(void *arg)
{
	static uint8_t cnt = 0;
	uint8_t thld = 1;
	switch(coLinkGetDeviceMode())
	{
		case DEVICE_MODE_SETTING:
			thld = 1;
			break;
		case DEVICE_MODE_SETTING_SELFAP:
			thld = 4;
			break;
		case DEVICE_MODE_WORK_NORMAL:
			Log_i("connect cloud successfully, then stop led timer");
			get_colink_mcu_handle()->switch_off();
			OS_TimerStop(&s_ledScanTmr);
			return;
		default:
			return;
	}
	
	if (++cnt >= thld)
	{
		cnt  = 0;
		if (switch_state == SWITCH_ON)
		{
			get_colink_mcu_handle()->switch_off();
		}
		else
		{
			get_colink_mcu_handle()->switch_on();
		}
	}
}
#endif

static void ln_scan_timep_tmr_cb(void *arg)
{
    COLINK_MCU_DRIVER_ADAPTER *mcu_drv =  get_colink_mcu_handle();

    if (mcu_drv->timep == 0)
    {
        Log_i("wait for timestamp init ... ");
        return;
    }

    mcu_drv->timep++;
    if(mcu_drv->cfg.dst_mode && mcu_drv->cfg.dst_next && mcu_drv->timep > mcu_drv->cfg.dst_next) {
        //colink_plug_msg_send(COLINK_PLUG_MSG_UPD_DST, NULL, 0);
        if(1==mcu_drv->cfg.dst_mode)
            mcu_drv->cfg.dst_mode = 2;
        else
            mcu_drv->cfg.dst_mode = 1;
        get_colink_mcu_handle()->cfg.dst_offset = mcu_drv->cfg.dst_next_offset;
        mcu_drv->cfg.dst_next = 0;
        mcu_drv->cfg.dst_next_offset = 0;
        mcu_drv->dst_delay_query = mcu_drv->timep + 10*24*60*60 + (OS_GetTicks() % 10000);
    }

    if(mcu_drv->cfg.dst_mode && mcu_drv->dst_delay_query && mcu_drv->timep > mcu_drv->dst_delay_query ) {
        colink_plug_msg_send(COLINK_PLUG_MSG_UPD_DST, NULL, 0);
        mcu_drv->dst_delay_query = 0;
    }
}

static void ln_scan_poweron_switch_tmr_cb(void *arg)
{
	uint8_t poweronResetFlag = POWERON_SWITCH_ON;
	int kvret = ln_kv_set((const char *)DEVICE_POWERON_RESET_WITHIN_3S, (void *)(&poweronResetFlag), sizeof(poweronResetFlag));
	if (KV_ERR_NONE != kvret)
	{
		Log_e("error ln_kv_set DEVICE_POWERON_RESET_WITHIN_3S with return %d", kvret);
	}
	else{
		Log_i("set DEVICE_POWERON_RESET_WITHIN_3S ON");
	}
}

static void ln_start_tmr(OS_Timer_t *_tmr, OS_TimerType type, OS_TimerCallback_t cb, void *arg, uint32_t periodMS)
{
	if (OS_OK != OS_TimerCreate(_tmr, type, cb, arg, periodMS))
	{
		Log_e("OS_TimerCreate fail!");
		while(1);
	}
	
	if (OS_OK != OS_TimerStart(_tmr))
	{
		Log_e("OS_TimerStart fail!");
		while(1);
	}
}

static void ln_start_key_scan(void)
{
	Log_i("start %s timer ... ", __func__);
	ln_start_tmr(&s_keyScanTmr, OS_TIMER_PERIODIC, ln_scan_key_tmr_cb, NULL, 100);
	Log_i("start %s timer ... suc!", __func__);
}

static void ln_start_led_scan(void)
{
	Log_i("start %s timer ... ", __func__);
	//ln_start_tmr(&s_ledScanTmr, OS_TIMER_PERIODIC, ln_scan_led_tmr_cb, NULL, 500);
	Log_i("start %s timer ... suc!", __func__);
}

static void ln_start_timep_scan(void)
{
	if (get_colink_mcu_handle()->get_timep() > 0)
	{
		Log_w("timep tmr has already started!");
		return;
	}
	Log_i("start %s timer ... ", __func__);
	ln_start_tmr(&s_timepTmr, OS_TIMER_PERIODIC, ln_scan_timep_tmr_cb, NULL, 1000);
	Log_i("start %s timer ... suc!", __func__);
}

static void ln_start_poweron_switch_scan(void)
{	
	uint8_t poweronResetFlag = POWERON_SWITCH_RESET;
	int kvret = ln_kv_set((const char *)DEVICE_POWERON_RESET_WITHIN_3S, (void *)(&poweronResetFlag), sizeof(poweronResetFlag));
	if (KV_ERR_NONE != kvret)
	{
		Log_e("error ln_kv_set DEVICE_POWERON_RESET_WITHIN_1S with return %d", kvret);
	}
	else{
		Log_i("set DEVICE_POWERON_RESET_WITHIN_3S RESET");
	}
	
	Log_i("start %s timer ... ", __func__);
	ln_start_tmr(&s_poweronSwitchScanTmr, OS_TIMER_ONCE, ln_scan_poweron_switch_tmr_cb, NULL, 3000);
	Log_i("start %s timer ... suc!", __func__);	
}

static bool ln_is_poweron_reset_xtimes(const uint8_t _time)
{
#if 1
    size_t r_len = 0;
    uint8_t pair_state = 0;
    uint8_t pair_state_clr = 0;

    if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&pair_state), sizeof(pair_state), &r_len)) {
        return false;
    }
    ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&pair_state_clr), sizeof(pair_state_clr));

    if(pair_state)
        return true;
    else
        return false;
#else
	size_t r_len = 0;
	uint8_t poweronCnt = 0;
	uint8_t poweronResetFlag = POWERON_SWITCH_ON;
	
	//get poweronCnt
	if (!ln_kv_has_key(DEVICE_POWERON_SWITCH_COUNT))
	{
		poweronCnt = 0;
		Log_w("cannot find key:DEVICE_POWERON_SWITCH_COUNT, so init with 0");
		int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
		if (KV_ERR_NONE != kvret)
		{
			Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
		}
	}
	
	if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt), &r_len)) {
		Log_e("ln_kv_get DEVICE_POWERON_SWITCH_COUNT error, goto default mode");
		goto EXIT_FALSE;
	}
	Log_i("read DEVICE_POWERON_SWITCH_COUNT : %d", poweronCnt);
	
	//check poweron reset flag
	if (!ln_kv_has_key(DEVICE_POWERON_RESET_WITHIN_3S))
	{
		Log_w("cannot find key:DEVICE_POWERON_RESET_WITHIN_3S");
		goto EXIT_FALSE;
	}
	
	poweronResetFlag = POWERON_SWITCH_ON;
	if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_POWERON_RESET_WITHIN_3S, (void *)(&poweronResetFlag), sizeof(poweronResetFlag), &r_len)) {
		Log_e("ln_kv_get DEVICE_POWERON_RESET_WITHIN_3S error, goto default mode");
		goto EXIT_FALSE;
	}
	
	if (POWERON_SWITCH_RESET == poweronResetFlag)
	{
		Log_i("POWERON_SWITCH_RESET detected!");
		if (++poweronCnt >= _time)
		{
			poweronCnt = 0;
			Log_i("Power on reset exceeds %d times!", _time);
			Log_i("DEVICE_POWERON_SWITCH_COUNT clear!");
			int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
			if (KV_ERR_NONE != kvret)
			{
				Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
			}
			
			goto EXIT_TRUE;
		}
		else
		{
			int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
			if (KV_ERR_NONE != kvret)
			{
				Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
			}
		}
	}
	else
	{
		//clear DEVICE_POWERON_SWITCH_COUNT
		if (poweronCnt > 0)
		{
			poweronCnt = 0;
			Log_i("DEVICE_POWERON_SWITCH_COUNT clear!");
			int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
			if (KV_ERR_NONE != kvret)
			{
				Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
			}	
		}	
	}
	
EXIT_FALSE:
	ln_start_poweron_switch_scan();
	return false;
	
EXIT_TRUE:
	Log_i("del DEVICE_CONFIG_PARA");
	//ln_kv_del(DEVICE_CONFIG_PARA);
	ln_start_poweron_switch_scan();
	return true;
#endif
}

static uint32_t ln_get_timep(void)
{
    uint32_t timep = 0;
 #if 0
    int time_zone_abs = get_colink_mcu_handle()->time_zone * 60 * 60;
    if(time_zone_abs < 0)
        time_zone_abs = -time_zone_abs;

    Log_d("%f %d", get_colink_mcu_handle()->time_zone, time_zone_abs);
    if(get_colink_mcu_handle()->timep)
    {
        if(get_colink_mcu_handle()->time_zone >= 0)
            timep = get_colink_mcu_handle()->timep + time_zone_abs;
        else
            timep = get_colink_mcu_handle()->timep - time_zone_abs;
    }
#else
    timep = get_colink_mcu_handle()->timep;
    if(timep)
        timep += get_colink_mcu_handle()->cfg.dst_offset * 60;
#endif
    return timep;
}

static uint32_t ln_utc_to_timep(char *time)
{
    char * pch;
    struct tm p;
    size_t r_len;

    Log_i("UTC: %s", time);

    //parse time
    pch = strtok(time,"ZT.-:");
    p.tm_year = atoi(pch) - 1900;

    pch = strtok(NULL, "ZT.-:");
    p.tm_mon = atoi(pch) - 1;

    pch = strtok(NULL, "ZT.-:");
    p.tm_mday = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_hour = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_min = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_sec = atoi(pch);

    return  (uint32_t)mktime(&p);
}

static void ln_update_timep(char* _time)
{
    char * pch;
    struct tm p;
    size_t r_len;

    Log_i("UTC: %s", _time);

    //parse time
    pch = strtok(_time,"ZT.-:");
    p.tm_year = atoi(pch) - 1900;

    pch = strtok(NULL, "ZT.-:");
    p.tm_mon = atoi(pch) - 1;

    pch = strtok(NULL, "ZT.-:");
    p.tm_mday = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_hour = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_min = atoi(pch);

    pch = strtok(NULL, "ZT.-:");
    p.tm_sec = atoi(pch);

    //start timep scan
    ln_start_timep_scan();

    //update timep
    get_colink_mcu_handle()->timep = (uint32_t)mktime(&p);

    Log_i("update timep: %d",get_colink_mcu_handle()->timep);
}

static void ln_mcu_key_gpio_init(void)
{
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();

    //init key gpio
    gpio_init_t_def InputConfig;
    InputConfig.dir   = GPIO_INPUT;
    InputConfig.pin   = COLINK_KEY_PIN;
    InputConfig.speed = GPIO_HIGH_SPEED;
    InputConfig.mode  = GPIO_MODE_DIGITAL;
    InputConfig.pull  = GPIO_PULL_UP;
    hal_gpio_init(COLINK_KEY_PORT,&InputConfig);

#ifdef COLINK_DEVICE_TYPE_SWITCH_EN
    gpio_init_t_def gpio_init;
    for(int i=0;i<OUTLET_SWITCH_KEY_NUM;i++) {
        memset(&gpio_init, 0, sizeof(gpio_init));
        gpio_init.dir   = GPIO_INPUT;
        gpio_init.pin   = g_outlet_switch_config[i].pin;
        gpio_init.speed = GPIO_HIGH_SPEED;
        gpio_init.mode  = GPIO_MODE_DIGITAL;
        gpio_init.pull  = GPIO_PULL_UP;
        hal_gpio_init(g_outlet_switch_config[i].port, &gpio_init);

        p_mcu_drv->switch_sta[i].state = hal_gpio_pin_read(g_outlet_switch_config[i].port, g_outlet_switch_config[i].pin);
        p_mcu_drv->switch_sta[i].switch_count = 0;
        p_mcu_drv->switch_sta[i].hold_tmr_count = 0;
    }
#endif
    //init tmr
    ln_start_key_scan();

}

static void ln_mcu_init(void)
{
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();
    //init timep
    p_mcu_drv->timep = 0;
    p_mcu_drv->cfg.led_online = 1;
    p_mcu_drv->cfg.dst_mode = 0;
    p_mcu_drv->cfg.time_zone = 0;
    //p_mcu_drv->usr_led_en = 1;
    p_mcu_drv->key_gpio_init();

    p_mcu_drv->check_reset_result = p_mcu_drv->check_reset(g_match_change_thed_times-1);

    {
        size_t r_len = 0;
        if (ln_kv_has_key(DEVICE_COLINK_MCU_CFG))
        {
            ln_kv_get((const char *)DEVICE_COLINK_MCU_CFG, (void *)(&get_colink_mcu_handle()->cfg), sizeof(mcu_usr_config_t), &r_len);
            Log_i("time_zone: %f",get_colink_mcu_handle()->cfg.time_zone);
            Log_i("time_zone: %f",get_colink_mcu_handle()->cfg.time_zone);
        }
    }

    //set colink mode
    //coLinkSetDeviceMode(DEVICE_MODE_START);
} 

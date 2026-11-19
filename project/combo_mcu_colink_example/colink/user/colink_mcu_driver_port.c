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
#include "colink_user_config.h"
#include "colink_remote_control.h"
#include "colink_rf433_app.h"

#include "usr_ctrl.h"

#include "hal/hal_misc.h"
#include "ln_kv_api.h"


#define MATCH_MODE_CHANGE_THLD_TIMES        4
#define MATCH_MODE_SWOTCH_CHANGETIMES       9
#define KEY_SCAN_TIMER                      (20)
#define KEY_CLICK_TIMEOUT                   (500/KEY_SCAN_TIMER)
#define KEY_DEBOUNCE_TIMER                  (60/KEY_SCAN_TIMER)
#define KEY_5S_LONG_PRESS                   (5000/KEY_SCAN_TIMER)

int g_match_change_thed_times = MATCH_MODE_CHANGE_THLD_TIMES;
int g_key_click_timeout = KEY_CLICK_TIMEOUT;
int g_key_long_press_time = KEY_5S_LONG_PRESS;
int g_key_mutli_click_count = 3;

static void ln_mcu_init(void);
static void ln_mcu_key_gpio_init(void);
static void ln_reset_factory(void);
static void ln_reset_usr_config(void);
static void ln_reset(void);
static void ln_update_timep(char* _time);
static uint32_t ln_get_timep(void);
static uint32_t ln_utc_to_timep(char *time);

static bool ln_is_poweron_reset_xtimes(void);

static int32_t _last_key_state = -1;
static uint32_t key_count = 0;
static uint32_t key_click_count = 0;
static uint32_t key_click_timer = 0;
static uint32_t key_debounce = 0;

static COLINK_MCU_DRIVER_ADAPTER s_colinkMcuDrvAdapter = {
    .timep = 0,

    .init = ln_mcu_init,
    .key_gpio_init = ln_mcu_key_gpio_init,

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
static OS_Timer_t s_timepTmr;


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
    ln_kv_del((const char *)DEVICE_COLINK_REMOTE_CTL);
    ln_kv_del((const char *)DEVICE_COLINK_RF433_LIST);
    ln_kv_del((const char *)DEVICE_COLINK_PLUG_MUTEX);
    ln_kv_del((const char *)DEVICE_COLINK_BACK_LIGHT);
    ln_kv_del((const char *)DEVICE_COLINK_SW_MODE);
    if(COLINK_DEV_TYPE_MPS == get_colink_usr_cfg()->type) {
        colink_energy_history_reset();
    }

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

static void ln_scan_key_switch_check(void)
{
    COLINK_MCU_DRIVER_ADAPTER *mcu_drv = get_colink_mcu_handle();
    colink_usr_config *usr_cfg = get_colink_usr_cfg();
    //uint8_t key_idx = 0;
    uint8_t key_state = 0;

    for(uint8_t i=0;i<usr_cfg->switch_num;i++) {
        key_state = hal_gpio_pin_read(usr_cfg->sw[i].port, usr_cfg->sw[i].pin); /**< Get the level of the button*/
        if(mcu_drv->switch_sta[i].state != key_state) {
            if((mcu_drv->switch_sta[i].debounce) < KEY_DEBOUNCE_TIMER) {
                mcu_drv->switch_sta[i].debounce++;
                continue;
            } else {
                mcu_drv->switch_sta[i].debounce = 0;
            }
            usrPlugCtlEvt evt;
            evt.ch = i+1;
            if(COLINK_KEY_ROCKER == usr_cfg->btn_type) {
                if(key_state == mcu_drv->switch_sta[i].active_level)
                    evt.op = COLINK_PLUG_OPR_ON;
                else
                    evt.op = COLINK_PLUG_OPR_OFF;
            } else if (COLINK_KEY_ROCKER_TOGGLE == usr_cfg->btn_type) {
                    evt.op = COLINK_PLUG_OPR_TOGGLE;
            }
            colink_plug_msg_send(COLINK_PLUG_BUTTON_PRESS, &evt, sizeof(usrPlugCtlEvt));
            //need_update = true;
            mcu_drv->switch_sta[i].state = key_state;
            mcu_drv->switch_sta[i].switch_count++;
            mcu_drv->switch_sta[i].hold_tmr_count = 0;
            //电平反转次数达到阈值，恢复出厂设置
            if(mcu_drv->switch_sta[i].switch_count > MATCH_MODE_SWOTCH_CHANGETIMES) {
                //need_restore = true;
                Log_i("factory reset");
                get_colink_mcu_handle()->reset_factory();
            }
            Log_i("key_state %d, op %d",key_state, evt.op);
            Log_i("idx %d,sta %d,switch %d,hold%d",i, mcu_drv->switch_sta[i].state, mcu_drv->switch_sta[i].switch_count, mcu_drv->switch_sta[i].hold_tmr_count);
        } else {
            //检查是否有多次电平翻转
            if(mcu_drv->switch_sta[i].switch_count) {
                mcu_drv->switch_sta[i].hold_tmr_count++;
                if(mcu_drv->switch_sta[i].hold_tmr_count > g_key_click_timeout) {
                        if(1 == mcu_drv->switch_sta[i].switch_count) {
                            /*usrPlugCtlEvt evt;
                            evt.ch = i+1;
                            evt.op = COLINK_PLUG_OPR_TOGGLE;
                            colink_plug_msg_send(COLINK_PLUG_BUTTON_PRESS, &evt, sizeof(usrPlugCtlEvt));*/
                        } else if (2 == mcu_drv->switch_sta[i].switch_count) {
                        } else if ((g_key_mutli_click_count+1) == mcu_drv->switch_sta[i].switch_count) {
                            if(COLINK_REMOTE_TYPE_RF433 == usr_cfg->remote_ctl_type)
                                colink_rf433_local_mode_config(i);
                            else
                                colink_remote_msg_send(COLINK_REMOTE_MSG_STUDY, &i, sizeof(uint8_t));
                        }
                    mcu_drv->switch_sta[i].switch_count = 0;
                    mcu_drv->switch_sta[i].hold_tmr_count = 0;
                }
                Log_i("sta %d,count %d,hold%d", mcu_drv->switch_sta[i].state, mcu_drv->switch_sta[i].switch_count, mcu_drv->switch_sta[i].hold_tmr_count);
            }
            mcu_drv->switch_sta[i].debounce = 0;
        }
    }
}

static void ln_scan_key_button_check(void)
{
    mcu_button_sta_t *btn_sta = get_colink_mcu_handle()->button_sta;
    colink_usr_config *usr_cfg = get_colink_usr_cfg();
    uint8_t key_idx = 0;
    uint8_t key_state = 0;

    for(uint8_t i=0;i<usr_cfg->switch_num;i++) {
        key_state = hal_gpio_pin_read(usr_cfg->sw[i].port, usr_cfg->sw[i].pin); /**< Get the level of the button*/
        if(btn_sta[i].state != key_state) {
            //消抖
            if((btn_sta[i].debounce) < KEY_DEBOUNCE_TIMER) {
                btn_sta[i].debounce++;
                continue;
            } else {
                btn_sta[i].debounce = 0;
            }
            //按键抬起
            if(key_state != btn_sta[i].active_level) {
                if(btn_sta[i].hold_tmr < g_key_long_press_time) {
                    usrPlugCtlEvt evt;
                    evt.ch = i+1;
                    evt.op = COLINK_PLUG_OPR_TOGGLE;
                    colink_plug_msg_send(COLINK_PLUG_BUTTON_PRESS, &evt, sizeof(usrPlugCtlEvt));
                    btn_sta[i].click_count++;
                    btn_sta[i].click_tmr = 0;
                    Log_i("idx %d,click_count %d", i, btn_sta[i].click_count);
                }
            }
            btn_sta[i].hold_tmr = 0;
            btn_sta[i].state = key_state;
        } else {
            if(key_state == btn_sta[i].active_level) {
                btn_sta[i].hold_tmr++;
                Log_i("idx %d,hold_tmr %d", i, btn_sta[i].hold_tmr);
                if(btn_sta[i].hold_tmr >= g_key_long_press_time
                    && btn_sta[i].hold_tmr < (g_key_long_press_time+1)) {
                    //长按5s事件
                    Log_i("long press 5s");
                    get_colink_mcu_handle()->reset_factory();
                }
                //Log_i("2 sta %d,switch %d,hold%d", mcu_drv->switch_sta[i].state, mcu_drv->switch_sta[i].switch_count, mcu_drv->switch_sta[i].hold_tmr_count);
            } else {
                if(btn_sta[i].click_count) {
                    btn_sta[i].click_tmr++;
                    if(btn_sta[i].click_tmr >= g_key_click_timeout) {
                        //上报多击事件
                        Log_i("idx %d,click_count %d evt", i, btn_sta[i].click_count);
                        if(1 == btn_sta[i].click_count) {
                            //do nothing
                        } else if (g_key_mutli_click_count == btn_sta[i].click_count) {
                            if(COLINK_REMOTE_TYPE_RF433 == usr_cfg->remote_ctl_type)
                                colink_rf433_local_mode_config(i);
                            else
                                colink_remote_msg_send(COLINK_REMOTE_MSG_STUDY, &i, sizeof(uint8_t));
                        }
                        btn_sta[i].click_count = 0;
                    }
                }
            }
            btn_sta[i].debounce = 0;
        }
    }
}


static void ln_scan_key_tmr_cb(void *arg)
{
    uint32_t key_state = 0;
    colink_usr_config *usr_cfg = get_colink_usr_cfg();

    if(1 == get_colink_factory_test_handle()->bl0937_verify \
            || get_colink_factory_test_handle()->waterlamp_enable \
            || get_colink_factory_test_handle()->enable \
            || !get_colink_mcu_handle()->bl0937_verified \
            || colinkGetUpgradeState())
    {
        key_state = 0;
        key_count = 0;
        key_debounce = 0;
        _last_key_state = -1;
        return ;
    }

    if(usr_cfg->switch_num) {
        if(COLINK_KEY_ROCKER_TOGGLE == usr_cfg->btn_type || COLINK_KEY_ROCKER == usr_cfg->btn_type)
            ln_scan_key_switch_check();
        else if(COLINK_KEY_BUTTON == usr_cfg->btn_type)
            ln_scan_key_button_check();
    }

    if(!usr_cfg->key_en)
        return ;

    key_state = hal_gpio_pin_read(usr_cfg->key.port, usr_cfg->key.pin); /**< Get the level of the button*/

    if(-1 == _last_key_state && usr_cfg->key_act_lvl == key_state)
    {
        return ;
    }

    //消抖:电平翻转需连续多次采样一致才确认,滤除继电器动作、电网干扰耦合到按键线的毛刺
    if((int32_t)key_state != _last_key_state)
    {
        if(key_debounce < KEY_DEBOUNCE_TIMER) {
            key_debounce++;
            return ;
        }
        key_debounce = 0;
    }
    else
    {
        key_debounce = 0;
    }

    if(key_count > g_key_long_press_time)
    {
        if (!usr_cfg->key_act_lvl == key_state && usr_cfg->key_act_lvl == _last_key_state) 
        {
            Log_i("long press up");
        }
    }
    else if(key_count == g_key_long_press_time)
    {
        Log_i("5s long press");
        //size_t r_len = 0;
        //uint8_t pair_state = 1;

        if(!get_colink_mcu_handle()->wifi_match_en && !get_colink_wifi_handle()->switch_wifi)
        {
            get_colink_mcu_handle()->reset_factory();
        }
    }
    else
    {
        key_click_timer++;
        if(!usr_cfg->key_act_lvl == key_state && usr_cfg->key_act_lvl == _last_key_state) {
            Log_i("btn 0 single click");
            usrPlugCtlEvt evt;
            evt.ch = 0;
            evt.op = COLINK_PLUG_OPR_TOGGLE;
            colink_plug_msg_send(COLINK_PLUG_BUTTON_PRESS, &evt, sizeof(usrPlugCtlEvt));
            if(get_colink_mcu_handle()->wifi_match_en) {
                get_colink_handle()->stop_wifi_match();
            }
            key_click_count ++;
            key_click_timer = 0;
        }
        if(key_click_count && key_click_timer >= g_key_click_timeout) {
            //单击控制继电器
            if(1 ==key_click_count) {

            } else { //多击进入遥控器配对状态,双击配置通道0，依次类推
                if(key_click_count >= g_key_mutli_click_count) {
                    uint8_t ch = key_click_count-g_key_mutli_click_count;
                    if(COLINK_REMOTE_TYPE_RF433 == usr_cfg->remote_ctl_type)
                        colink_rf433_local_mode_config(ch);
                    else
                        colink_remote_msg_send(COLINK_REMOTE_MSG_STUDY, &ch, sizeof(uint8_t));
                }
            }
            key_click_count = 0;
            key_click_timer = 0;
        } 
    }

    if(usr_cfg->key_act_lvl == key_state)
    {
        key_count++;
    }
    else
    {
        key_count = 0;
    }

    _last_key_state = key_state;
}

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
	ln_start_tmr(&s_keyScanTmr, OS_TIMER_PERIODIC, ln_scan_key_tmr_cb, NULL, KEY_SCAN_TIMER);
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

static bool ln_is_poweron_reset_xtimes(void)
{
    colink_usr_config *usr_cfg = get_colink_usr_cfg();

    if(0 == usr_cfg->dev_rst_pwr_on_cnt) {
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
    } else {
        size_t r_len = 0;
        uint8_t poweronCnt = 0;
        uint8_t poweronResetFlag = POWERON_SWITCH_ON;
        uint8_t _time = usr_cfg->dev_rst_pwr_on_cnt-1;

        //get poweronCnt
        if (!ln_kv_has_key(DEVICE_POWERON_SWITCH_COUNT)) {
            poweronCnt = 0;
            Log_w("cannot find key:DEVICE_POWERON_SWITCH_COUNT, so init with 0");
            int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
            if (KV_ERR_NONE != kvret) {
                Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
            }
        }

        if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt), &r_len)) {
            Log_e("ln_kv_get DEVICE_POWERON_SWITCH_COUNT error, goto default mode");
            goto EXIT_FALSE;
        }
        Log_i("read DEVICE_POWERON_SWITCH_COUNT : %d", poweronCnt);

        //check poweron reset flag
        if (!ln_kv_has_key(DEVICE_POWERON_RESET_WITHIN_3S)) {
            Log_w("cannot find key:DEVICE_POWERON_RESET_WITHIN_3S");
            goto EXIT_FALSE;
        }

        poweronResetFlag = POWERON_SWITCH_ON;
        if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_POWERON_RESET_WITHIN_3S, (void *)(&poweronResetFlag), sizeof(poweronResetFlag), &r_len)) {
            Log_e("ln_kv_get DEVICE_POWERON_RESET_WITHIN_3S error, goto default mode");
            goto EXIT_FALSE;
        }

        if (POWERON_SWITCH_RESET == poweronResetFlag) {
            Log_i("POWERON_SWITCH_RESET detected!");
            if (++poweronCnt >= _time) {
                poweronCnt = 0;
                Log_i("Power on reset exceeds %d times!", _time);
                Log_i("DEVICE_POWERON_SWITCH_COUNT clear!");
                int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
                if (KV_ERR_NONE != kvret) {
                    Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
                }

                goto EXIT_TRUE;
            } else {
                int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
                if (KV_ERR_NONE != kvret) {
                    Log_e("error ln_kv_set DEVICE_POWERON_SWITCH_COUNT with return %d", kvret);
                }
            }
        } else {
            //clear DEVICE_POWERON_SWITCH_COUNT
            if (poweronCnt > 0) {
                poweronCnt = 0;
                Log_i("DEVICE_POWERON_SWITCH_COUNT clear!");
                int kvret = ln_kv_set((const char *)DEVICE_POWERON_SWITCH_COUNT, (void *)(&poweronCnt), sizeof(poweronCnt));
                if (KV_ERR_NONE != kvret) {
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
        ln_reset_factory();
        //ln_start_poweron_switch_scan();
        return true;
    }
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
    //size_t r_len;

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
    //size_t r_len;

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
    colink_usr_config *usr_cfg = get_colink_usr_cfg();

    //init key gpio
    if(usr_cfg->key_en)
    {
        gpio_init_t_def InputConfig;
        InputConfig.dir   = GPIO_INPUT;
        InputConfig.speed = GPIO_HIGH_SPEED;
        InputConfig.mode  = GPIO_MODE_DIGITAL;
        if(usr_cfg->key_act_lvl)
            InputConfig.pull  = GPIO_PULL_DOWN;
        else
            InputConfig.pull  = GPIO_PULL_UP;
        InputConfig.pin = usr_cfg->key.pin;
        hal_gpio_init(usr_cfg->key.port,&InputConfig);
    }

    if(usr_cfg->switch_num) {
        gpio_init_t_def gpio_init;

        if(COLINK_KEY_ROCKER_TOGGLE == usr_cfg->btn_type || COLINK_KEY_ROCKER == usr_cfg->btn_type) {
            memset(p_mcu_drv->switch_sta, 0, sizeof(mcu_switch_sta_t)*MAX_PLUG_OUTLET_NUM);
        } else if(COLINK_KEY_BUTTON == usr_cfg->btn_type) {
            memset(p_mcu_drv->button_sta, 0, sizeof(mcu_button_sta_t)*MAX_PLUG_OUTLET_NUM);
        }

        for(int i=0;i<usr_cfg->switch_num;i++) {
            memset(&gpio_init, 0, sizeof(gpio_init));
            gpio_init.dir   = GPIO_INPUT;
            gpio_init.speed = GPIO_HIGH_SPEED;
            gpio_init.mode  = GPIO_MODE_DIGITAL;
            if(usr_cfg->sw_act_lvl)
                gpio_init.pull  = GPIO_PULL_DOWN;
            else
                gpio_init.pull  = GPIO_PULL_UP;
            gpio_init.pin   = usr_cfg->sw[i].pin;
            hal_gpio_init(usr_cfg->sw[i].port, &gpio_init);
        }
        //OS_MsDelay(200);
        for(int i=0;i<usr_cfg->switch_num;i++) {
            if(COLINK_KEY_BUTTON == usr_cfg->btn_type) {
                p_mcu_drv->button_sta[i].active_level = usr_cfg->sw_act_lvl;
                p_mcu_drv->button_sta[i].state = !p_mcu_drv->button_sta[i].active_level;
            }

            //首次上电，翘板不起作用，优先通电反应生效
            if(COLINK_KEY_ROCKER_TOGGLE == usr_cfg->btn_type || COLINK_KEY_ROCKER == usr_cfg->btn_type) {
                uint8_t high_lvl = 0;

                //采样3次防止抖动
                for(int j=0;j<3;j++) {
                    if(hal_gpio_pin_read(usr_cfg->sw[i].port, usr_cfg->sw[i].pin))
                        high_lvl++;
                    OS_MsDelay(20);
                }
                p_mcu_drv->switch_sta[i].active_level = usr_cfg->sw_act_lvl;
                p_mcu_drv->switch_sta[i].state = high_lvl > 1 ? 1 : 0;
            }
        }
    }

    _last_key_state = -1;
    key_count = 0;
    key_debounce = 0;
    ln_start_key_scan();
}

static void ln_mcu_init(void)
{
    COLINK_MCU_DRIVER_ADAPTER *p_mcu_drv = get_colink_mcu_handle();
    colink_usr_config *usr_cfg = get_colink_usr_cfg();
    //init timep
    p_mcu_drv->timep = 0;
    p_mcu_drv->cfg.led_online = 1;
    p_mcu_drv->cfg.dst_mode = 0;
    p_mcu_drv->cfg.time_zone = 0;

    p_mcu_drv->check_reset_result = p_mcu_drv->check_reset();

    {
        size_t r_len = 0;
        if (ln_kv_has_key(DEVICE_COLINK_MCU_CFG))
        {
            ln_kv_get((const char *)DEVICE_COLINK_MCU_CFG, (void *)(&get_colink_mcu_handle()->cfg), sizeof(mcu_usr_config_t), &r_len);
            Log_i("time_zone: %f",get_colink_mcu_handle()->cfg.time_zone);
            Log_i("time_zone: %f",get_colink_mcu_handle()->cfg.time_zone);
        }
        if (ln_kv_has_key(DEVICE_COLINK_BACK_LIGHT))
        {
            ln_kv_get((const char *)DEVICE_COLINK_BACK_LIGHT, (void *)(&get_colink_mcu_handle()->backlight_en), sizeof(uint8_t), &r_len);
        }
        if (ln_kv_has_key(DEVICE_COLINK_SW_MODE))
        {
            ln_kv_get((const char *)DEVICE_COLINK_SW_MODE, (void *)(&get_colink_mcu_handle()->sw_cfg), sizeof(mcu_sw_cfg_t), &r_len);
            //Log_i("time_zone: %f",get_colink_mcu_handle()->cfg.time_zone);
            //Log_i("time_zone: %f",get_colink_mcu_handle()->cfg.time_zone);
        }
        if(COLINK_DEV_TYPE_MPS == get_colink_usr_cfg()->type) {
            if (ln_kv_has_key(DEVICE_COLINK_BL_RATIO))
                get_colink_mcu_handle()->bl0937_verified = 1;
        } else {
            get_colink_mcu_handle()->bl0937_verified = 1;
        }
    }
    if(usr_cfg->click_timeout) {
        g_key_click_timeout = usr_cfg->click_timeout / KEY_SCAN_TIMER;
    }
    if(usr_cfg->long_press_tm) {
        g_key_long_press_time = usr_cfg->long_press_tm / KEY_SCAN_TIMER;
    }
    if(usr_cfg->mutli_click_count) {
        g_key_mutli_click_count = usr_cfg->mutli_click_count;
    }

    //set colink mode
    //coLinkSetDeviceMode(DEVICE_MODE_START);
} 

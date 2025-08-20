#include "colink_port.h"

#include "usr_app.h"
#include "usr_ctrl.h"
#include "ln_kv_api.h"

#include "lwip/init.h"
#include "json/cJSON.h"
#include "colink_define.h"
#include "colink_profile.h"
#include "colink_setting.h"
#include "colink_sysadapter.h"

#include "colink_mcu_driver_port.h"
#include "colink_wifi_driver_port.h"
#include "colink_ble_driver_port.h"
#include "colink_lan.h"
#include "colink_light_control.h"
#include "colink_factory_test.h"

#include "usr_ble_app.h"

static void colink_init(void *pDta);
static void colink_check_id(void *pDta);
static void colink_check_factory_mode(void *pDta);
static void colink_check_para(void *pDta);
static void colink_match_mode(void *pDta);
static void colink_connect_ap(void *pDta);

#define DEFAULT_EXIT_MATCH_TIMEOUT                  (180)
#define DEFAULT_ENTER_MATCH_TIMEOUT                 (10)

int colink_match_timeout = DEFAULT_EXIT_MATCH_TIMEOUT;

typedef enum{
	COLINK_EVENT_CHECK_ID = 1,
	COLINK_EVENT_CHECK_FACTORY,
	COLINK_EVENT_CHECK_PARA,
	COLINK_EVENT_NO_PARA,
	COLINK_EVENT_HAS_PARA,
	COLINK_EVENT_INIT,
	COLINK_EVENT_CONNECT_AP
} COLINK_EVENT_TYPE;

enum {
    COLINK_PAIR_IDLE    = 0,
    COLINK_PAIR_EN,
};


static usr_stat_transf s_stateTran[] = {
		{DEVICE_MODE_INVALID,		COLINK_EVENT_INIT,			DEVICE_MODE_INIT,			colink_init},
		{DEVICE_MODE_INIT,			COLINK_EVENT_CHECK_ID,		DEVICE_MODE_GET_DEVICEID,	colink_check_id},
		{DEVICE_MODE_GET_DEVICEID,	COLINK_EVENT_CHECK_FACTORY,	DEVICE_MODE_FACTORY,		colink_check_factory_mode},
		{DEVICE_MODE_FACTORY,	    COLINK_EVENT_CHECK_PARA,	DEVICE_MODE_START,			colink_check_para},
		{DEVICE_MODE_START,			COLINK_EVENT_NO_PARA,		DEVICE_MODE_SETTING,		colink_match_mode},
		{DEVICE_MODE_START,			COLINK_EVENT_HAS_PARA,		DEVICE_MODE_WORK_NORMAL,	colink_connect_ap},
		{DEVICE_MODE_SETTING,		COLINK_EVENT_CONNECT_AP,	DEVICE_MODE_WORK_NORMAL,	colink_connect_ap}
};

static usr_fsm_t s_colinkFsm = {
	.state = DEVICE_MODE_INVALID,
	.transNum = sizeof(s_stateTran) / sizeof(usr_stat_transf),
	.fsmTbl = s_stateTran,
};
static OS_Timer_t g_colink_match_timer;
static int g_colink_match_timer_count = 0;

static usr_fsm_t* get_colink_fsm()
{
	return &s_colinkFsm;
}

//colink adapter api
static void colink_start(void);
static void colink_stop_wifi_match(void);

static COLINK_ADAPTER s_colinkAdapter = {
	.start = colink_start,
	.stop_wifi_match = colink_stop_wifi_match,
};

COLINK_ADAPTER* get_colink_handle()
{
	return &s_colinkAdapter;
}

static void print_software_ver()
{
	Log_i("LWIP Ver: %s", LWIP_VERSION_STRING);
	Log_i("LN SDK Ver: %s", SDK_VERSION);
	Log_i("APP Ver: %s", COLINK_FW_VERSION);
	Log_i("CoLink Lib Ver: %s", colinkGetVersion());
	Log_i("cJson Ver: %s", cJSON_Version());
	Log_i("Free heap: %d",OS_GetFreeHeapSize());
}

static void colink_stop_wifi_match(void)
{
    get_colink_ble_handle()->stop();
    if(get_colink_wifi_handle()->bWifiInited)
        get_colink_wifi_handle()->stop();
    OS_TimerStop(&g_colink_match_timer);
    get_colink_mcu_handle()->wifi_match_en = 0;
    colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);
}


static uint8_t colink_read_match_mode_para(void)
{
	size_t r_len = 0;
	uint8_t matchMode = MATCH_BLE;
	if (!ln_kv_has_key(DEVICE_MATCH_MODE_PARA))
	{
		Log_i("cannot find key DEVICE_MATCH_MODE_PARA, so init with MATCH_BLE");
		int kvret = ln_kv_set((const char *)DEVICE_MATCH_MODE_PARA, (void *)(&matchMode), sizeof(matchMode));
		if (KV_ERR_NONE != kvret)
		{
			Log_e("error ln_kv_set DEVICE_MATCH_MODE_PARA with return %d", kvret);
		}
	}
	else
	{
		if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_MATCH_MODE_PARA, (void *)(&matchMode), sizeof(matchMode), &r_len)) {
			Log_e("ln_kv_get DEVICE_MATCH_MODE_PARA error, goto ble match");
			matchMode = MATCH_BLE;
		}
		else
		{
			Log_i("get match mode : %d", matchMode);
		}
	}
	
	return matchMode;
}

static void colink_match_tmr_cb(void *arg)
{
    int match_state = COLINK_PAIR_IDLE;
    g_colink_match_timer_count++;
    if(DEFAULT_ENTER_MATCH_TIMEOUT == g_colink_match_timer_count)
    {
        match_state = COLINK_PAIR_EN;
        ln_kv_set((const char *)DEVICE_MATCH_STATE, (void *)(&match_state), sizeof(match_state));
        Log_e("COLINK_PAIR_EN");
    }

    if(g_colink_match_timer_count >= colink_match_timeout)//180
    {
        match_state = COLINK_PAIR_IDLE;
        ln_kv_set((const char *)DEVICE_MATCH_STATE, (void *)(&match_state), sizeof(match_state));

        get_colink_ble_handle()->stop();
        if(get_colink_wifi_handle()->bWifiInited)
            get_colink_wifi_handle()->stop();
        OS_TimerStop(&g_colink_match_timer);
        if (ln_kv_has_key(DEVICE_CONFIG_PARA))
        {
            ColinkLinkInfo colinkInfoCopy = {0};
            size_t r_len = 0;
            ln_kv_get((const char *)DEVICE_CONFIG_PARA, (void *)(&colinkInfoCopy), sizeof(colinkInfoCopy), &r_len);
            strcpy(get_colink_wifi_handle()->ssid_buf(), colinkInfoCopy.ssid);
            strcpy(get_colink_wifi_handle()->pwd_buf(), colinkInfoCopy.password);
            coLinkSetDeviceMode(DEVICE_MODE_START);
            OS_SemaphoreRelease(&get_colink_wifi_handle()->ConnectApSemaphore);
            colink_light_set_mode(COLINK_LIGHT_MODE_NO_WIFI);
            //colink_light_msg_send(COLINK_LIGHT_MSG_UPDATE, NULL, 0);
        }
        else
        {
            //colink_light_msg_send(COLINK_LIGHT_MSG_PAIR_FAIL, NULL, 0);
            colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);
        }
        get_colink_mcu_handle()->wifi_match_en = 0;

        Log_e("COLINK_PAIR_FAIL");
    }
}

static void colink_init(void *pDta)
{
	//print
	print_software_ver();

	init_log_lvl();
	get_colink_xcrypt_handle()->init();
	get_colink_mcu_handle()->init();
	get_colink_wifi_handle()->init();
	get_colink_lan_handle()->init();
	Log_i("Free heap: %d",OS_GetFreeHeapSize());

    if (OS_OK != OS_TimerCreate(&g_colink_match_timer, OS_TIMER_PERIODIC, colink_match_tmr_cb, NULL, 1000))
    {
        Log_e("OS_TimerCreate fail!");
        while(1);
    }

	//check if factory test
	colink_start_fsm(get_colink_fsm(), COLINK_EVENT_CHECK_ID, NULL);
}

static bool colink_get_id_info(void)
{
    int has_devid = ln_kv_has_key((const char *)DEVICE_COLINK_ID);
    int has_apikey = ln_kv_has_key((const char *)DEVICE_COLINK_APIKEY);
    int has_chipid = ln_kv_has_key((const char *)DEVICE_COLINK_CHIPID);
    int has_model = ln_kv_has_key((const char *)DEVICE_COLINK_MODEL);
    int has_uiid = ln_kv_has_key((const char *)DEVICE_COLINK_UIID);
    COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();

#ifdef COLINK_DEVELOP_MODE
    if(has_apikey && has_devid)
#else
    if(has_apikey && has_devid && has_model && has_uiid)
#endif
    {
        size_t r_len = 0;

        Log_i("use store key\n");
        //read deviceId
        ln_kv_get((const char *)DEVICE_COLINK_ID, (void *)(p_xcrypt->colinkId), COLINK_ID_LEN, &r_len);
        Log_i("DeviceId: %s", p_xcrypt->colinkId);
        strcpy(p_xcrypt->colinkBleName, BLE_NAME_PRE);
        strcat(p_xcrypt->colinkBleName, (char*)p_xcrypt->colinkId);
        strcpy(p_xcrypt->colinkSoftapName, SOFTAP_NAME_PRE);
        strcat(p_xcrypt->colinkSoftapName, (char*)p_xcrypt->colinkId);
        ln_kv_ble_name_update(p_xcrypt->colinkBleName, strlen(p_xcrypt->colinkBleName));

        ln_kv_get((const char *)DEVICE_COLINK_APIKEY, (void *)(p_xcrypt->colinkApikey), COLINK_APIKEY_LEN, &r_len);

        Log_i("Apikey: %s", p_xcrypt->colinkApikey);

#ifdef COLINK_DEVELOP_MODE
        strcpy(p_xcrypt->colinkModel, COLINK_TEST_MODEL);
        p_xcrypt->colinkUiid =  COLINK_TEST_UIID;
        strcpy(p_xcrypt->colinkChipid, COLINK_TEST_CHIPID);
        ln_kv_set((const char *)DEVICE_COLINK_MODEL, (void *)(p_xcrypt->colinkModel), COLINK_MODEL_LEN);
        ln_kv_set((const char *)DEVICE_COLINK_UIID, (void *)(&p_xcrypt->colinkUiid), sizeof(int));
        ln_kv_set((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), COLINK_CHIPID_LEN);
#else
        ln_kv_get((const char *)DEVICE_COLINK_MODEL, (void *)(p_xcrypt->colinkModel), COLINK_MODEL_LEN, &r_len);
        ln_kv_get((const char *)DEVICE_COLINK_UIID, (void *)(&p_xcrypt->colinkUiid), sizeof(int), &r_len);

        if(has_chipid)
        {
            ln_kv_get((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), COLINK_CHIPID_LEN, &r_len);
        }
        else
        {
            uint8_t colink_chip_id[16];

            hal_flash_read_unique_id(colink_chip_id);
            for(int i=0;i<16;i++) {
                sprintf(&p_xcrypt->colinkChipid[i*2], "%02x", colink_chip_id[i]);
            }
            p_xcrypt->colinkChipid[32] = '\0';
            ln_kv_set((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), COLINK_CHIPID_LEN);
        }
#endif

        Log_i("colinkModel: %s", p_xcrypt->colinkModel);
        Log_i("colinkUiid: %d", p_xcrypt->colinkUiid);
        Log_i("ChipID: %s", p_xcrypt->colinkChipid);
        #if 0
        //chipid
        if (!has_chipid)
        {
        #if 0
            uint8_t *colink_chip_id = get_colink_xcrypt_handle()->colinkChipid;
            uint16_t chip_id[16];
            hal_flash_read_unique_id(chip_id);
            for(int i=0;i<16;i++)
            {
                sprintf(colink_chip_id+i*2,"%02x", chip_id[i]);
            }
            colink_chip_id[32] = '\0';
            
        #else
            uint8_t mac_addr[6] = {0};
            if (0 != sysparam_sta_mac_get(mac_addr))
            {
                return false;
            }
            for(int i=0;i<6;i++) {
                sprintf(&p_xcrypt->colinkChipid[i*2], "%02x", mac_addr[i]);
            }
            p_xcrypt->colinkChipid[12] = '\0';
        #endif
            ln_kv_set((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), strlen(p_xcrypt->colinkChipid) + 1);
            //strcpy(get_colink_xcrypt_handle()->colinkChipid, COLINK_TEST_CHIPID);
        }
        else
        {
            ln_kv_get((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), COLINK_CHIPID_LEN, &r_len);
        }
        #endif
        //Log_i("ChipID: %s", p_xcrypt->colinkChipid);
        return true;
    }
    else
    {
#ifdef COLINK_DEVELOP_MODE
        Log_i("use default key\n");
        strcpy(p_xcrypt->colinkId, COLINK_TEST_PID);
        strcpy(p_xcrypt->colinkApikey, COLINK_TEST_APIKEY);
        strcpy(p_xcrypt->colinkChipid, COLINK_TEST_CHIPID);
        strcpy(p_xcrypt->colinkModel, COLINK_TEST_MODEL);
        p_xcrypt->colinkUiid =  COLINK_TEST_UIID;

        ln_kv_set((const char *)DEVICE_COLINK_ID, (void *)(p_xcrypt->colinkId), strlen(p_xcrypt->colinkId) + 1);
        ln_kv_set((const char *)DEVICE_COLINK_APIKEY, (void *)(p_xcrypt->colinkApikey), strlen(p_xcrypt->colinkApikey) + 1);
        ln_kv_set((const char *)DEVICE_COLINK_CHIPID, (void *)(p_xcrypt->colinkChipid), strlen(p_xcrypt->colinkChipid) + 1);
        ln_kv_set((const char *)DEVICE_COLINK_MODEL, (void *)(p_xcrypt->colinkModel), strlen(p_xcrypt->colinkChipid) + 1);
        ln_kv_set((const char *)DEVICE_COLINK_UIID, (void *)(&p_xcrypt->colinkUiid), sizeof(int));

        strcpy(p_xcrypt->colinkBleName, BLE_NAME_PRE);
        strcat(p_xcrypt->colinkBleName, (char*)p_xcrypt->colinkId);
        strcpy(p_xcrypt->colinkSoftapName, SOFTAP_NAME_PRE);
        strcat(p_xcrypt->colinkSoftapName, (char*)p_xcrypt->colinkId);
        ln_kv_ble_name_update(p_xcrypt->colinkBleName, strlen(p_xcrypt->colinkBleName));
        return true;
#else
        return false;
#endif
    }
}

static void colink_check_id(void *pDta)
{
#if 0
	while (!colink_get_id_info())
	{
		OS_MsDelay(1000);
		Log_i("wait for get colink id info ... ");
	}
#endif
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact =  get_colink_factory_test_handle();

    p_fact->get_id_info = colink_get_id_info();
    if(p_fact->get_id_info) {
        COLINK_XCRYPT_DRIVER_ADAPTER *p_xcrypt = get_colink_xcrypt_handle();
        memset(p_xcrypt->pKeyMd5, 0, AES_CBC_KEY_MD5_LENGTH);
        p_xcrypt->md5(p_xcrypt->colinkApikey, p_xcrypt->pKeyMd5);
    }
    colink_start_fsm(get_colink_fsm(), COLINK_EVENT_CHECK_FACTORY, NULL);
}

static void colink_check_factory_mode(void *pDta)
{
    COLINK_FACTORY_TEST_DRIVER_ADAPTER *p_fact =  get_colink_factory_test_handle();

    if(!p_fact->get_id_info)
    {
        p_fact->init();
    }
    else
    {
        p_fact->check_factory_enter();
    }

    Log_i("colink_check_factory_mode %d\n", p_fact->enable);
    while (p_fact->enable)
    {
        OS_Delay(1);
    }
    colink_start_fsm(get_colink_fsm(), COLINK_EVENT_CHECK_PARA, NULL);
}


static void colink_check_para(void *pDta)
{
    int evt = COLINK_EVENT_NO_PARA;

    coLinkSetDeviceMode(DEVICE_MODE_START);

    //check power on reset cnt
    if (get_colink_mcu_handle()->check_reset_result)
    {
        uint8_t matchMode = MATCH_BLE;//colink_read_match_mode_para() == MATCH_SOFTAP ? MATCH_BLE : MATCH_SOFTAP;
        int kvret = ln_kv_set((const char *)DEVICE_MATCH_MODE_PARA, (void *)(&matchMode), sizeof(matchMode));
        if (KV_ERR_NONE != kvret)
        {
            Log_e("error ln_kv_set DEVICE_MATCH_MODE_PARA with return %d", kvret);
        }
        coLinkSetDeviceMode(DEVICE_MODE_SETTING);
    }
    else
    {
        //check para
        ColinkLinkInfo colinkInfoCopy = {0};
        size_t r_len = 0;
        int match_state = COLINK_PAIR_IDLE;

        if (ln_kv_has_key(DEVICE_MATCH_STATE))
        {
            ln_kv_get((const char *)DEVICE_MATCH_STATE, (void *)(&match_state), sizeof(match_state), &r_len);
        }

        /*if(COLINK_PAIR_EN == match_state && !ln_kv_has_key(DEVICE_CONFIG_PARA))
        {
            colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);
            while(1)
            {
                OS_Delay(10);
            }
        }*/

        if (KV_ERR_NONE != ln_kv_get((const char *)DEVICE_CONFIG_PARA, (void *)(&colinkInfoCopy), sizeof(colinkInfoCopy), &r_len)) {
            Log_i("ln_kv_get DEVICE_CONFIG_PARA error, goto match mode");
            coLinkSetDeviceMode(DEVICE_MODE_SETTING);

            evt = COLINK_EVENT_NO_PARA;
        } else {
            strcpy(get_colink_wifi_handle()->ssid_buf(), colinkInfoCopy.ssid);
            strcpy(get_colink_wifi_handle()->pwd_buf(), colinkInfoCopy.password);
            OS_SemaphoreRelease(&get_colink_wifi_handle()->ConnectApSemaphore);

            evt = COLINK_EVENT_HAS_PARA;
        }
    }
    colink_start_fsm(get_colink_fsm(), evt, NULL);
}

static void colink_softap_match(void *pDta)
{
	Log_i("start softap match ... ");
	coLinkSetDeviceMode(DEVICE_MODE_SETTING_SELFAP);

	get_colink_wifi_handle()->cfg_softap(get_colink_xcrypt_handle()->colinkSoftapName, SOFTAP_PWD);
    if (LN_TRUE != get_colink_wifi_handle()->start_softap()) {
        Log_e("start softapcfg failed!");
    }

    colinkSettingStart();
}

static void colink_ble_match(void *pDta)
{
	Log_i("start ble matching ... ");
	get_colink_ble_handle()->init();
	get_colink_ble_handle()->start();
	
	//ble match
	while(1)
	{
		if (get_colink_wifi_handle()->wait_for_connect(5000))
		{
			Log_i("ble wifi match done!");
			OS_SemaphoreRelease(&get_colink_wifi_handle()->ConnectApSemaphore);
			break;
		}
		Log_i("wait for ble connect ... ");
		Log_d("Free heap: %d",OS_GetFreeHeapSize());
		//Log_i("timep: %d", get_colink_mcu_handle()->get_timep());
	}
}

static void colink_match_mode(void *pDta)
{
    uint8_t matchMode = colink_read_match_mode_para();

    g_colink_match_timer_count = 0;
    if (ln_kv_has_key(DEVICE_MATCH_STATE))
    {
        ln_kv_del((const char *)DEVICE_MATCH_STATE);
    }
    OS_TimerStart(&g_colink_match_timer);
    get_colink_mcu_handle()->wifi_match_en = 1;

    switch(matchMode)
    {
        case MATCH_SOFTAP:
            //colink_light_msg_send(COLINK_LIGHT_MSG_AP_PAIR, NULL, 0);
            colink_light_set_mode(COLINK_LIGHT_MODE_AP_PAIR);
            colink_softap_match(pDta);
            break;
        case MATCH_BLE:
            //colink_light_msg_send(COLINK_LIGHT_MSG_BLE_PAIR, NULL, 0);
            colink_light_set_mode(COLINK_LIGHT_MODE_BLE_PAIR);
            colink_ble_match(pDta);
            break;
        default:
            Log_e("unknow match mode : %d", matchMode);
    }

    colink_start_fsm(get_colink_fsm(), COLINK_EVENT_CONNECT_AP, NULL);
}

static void colink_connect_ap(void *pDta)
{
    //Wait for network link up
    while(1)
    {
        if (get_colink_wifi_handle()->wait_for_connect(1000))
        {
            Log_i("wifi match done!");
            get_colink_wifi_handle()->sta_connect();
        }

        if (get_colink_wifi_handle()->wait_for_ip(1000))
        {
            break;
        }
        Log_i("wait for getting ip ... ");
        Log_i("Free heap: %d",OS_GetFreeHeapSize());
    }
    if (ln_kv_has_key(DEVICE_MATCH_STATE))
    {
        ln_kv_del((const char *)DEVICE_MATCH_STATE);
    }
    if(get_colink_mcu_handle()->wifi_match_en)
        get_colink_mcu_handle()->reset_usr_config();
    get_colink_mcu_handle()->wifi_match_en = 0;
    OS_TimerStop(&g_colink_match_timer);

#if COLINK_MDNS_SUPPORT
    get_colink_wifi_handle()->mdns_init();
#endif

    colinkProcessStart();
    colink_light_set_mode(COLINK_LIGHT_MODE_NO_SERVER);
    //colink_light_msg_send(COLINK_LIGHT_MSG_WIFI_CONN, NULL, 0);
}

static void colink_start()
{
    Log_i("colink_start ... ");
    colink_start_fsm(get_colink_fsm(), COLINK_EVENT_INIT, NULL);
    Log_i("colink_start end... ");
}

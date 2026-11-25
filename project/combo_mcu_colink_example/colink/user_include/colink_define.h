#ifndef __COLINK_DEFINE_H__
#define __COLINK_DEFINE_H__

#include "utils/debug/log.h"
#include "flash_partition_table.h"

//#include "usr_ctrl.h"

#define os_printf(...)		Log_i(__VA_ARGS__)

typedef enum
{
    SIG_NETWORK_INIT                      = 1,
    SIG_NETWORK_COLINK_INIT                    = 2,
    SIG_NETWORK_JOIN_AP_ERR                  = 3,
    SIG_NETWORK_ESPTOUCH_START  = 4,
    SIG_NETWORK_ESPTOUCH_STOP   = 5,
    SIG_NETWORK_SETTING_START   = 6,
    SIG_NETWORK_SETTING_STOP   = 7,
    SIG_NETWORK_SOCKET_TEST   = 8,
    SIG_NETWORK_COLINK_PROCESS = 9,
}ColinkSignalSet;

#define DEVICE_CONFIG_START_SEC (0x37C)


#define COLINK_FW_VERSION               "2.2.5"
#define COLINK_HW_VERSION               "1.0.0"
//#define COLINK_DEVELOP_MODE             (1)


//mps #1 //ota test en, ver < 2.0.4
#define COLINK_TEST_PID                 "10026b37d3"
#define COLINK_TEST_APIKEY              "bfe85cd9-3abd-4647-b754-ee8c3f5b250e"
#define COLINK_TEST_CHIPID              "03000d845a875401"
#define COLINK_TEST_MODEL               "LN-882-MPS"//Metered power strip
#define COLINK_TEST_UIID                (182)


//mps #2
//#define COLINK_TEST_PID                 "10026b37d5"
//#define COLINK_TEST_APIKEY              "e4200580-e922-4302-96e3-45d27fdf8b97"
//#define COLINK_TEST_CHIPID              "03000d845a875403"
//#define COLINK_TEST_MODEL               "LN-882-MPS"//Metered power strip
//#define COLINK_TEST_UIID                (182)


//mps #custom 1
//#define COLINK_TEST_PID                 "10026b37d8"
//#define COLINK_TEST_APIKEY              "cfe85b7c-c07b-4866-a122-3310f6058187"
//#define COLINK_TEST_CHIPID              "03000d845a875405"
//#define COLINK_TEST_MODEL               "LN-882-MPS"//Metered power strip
//#define COLINK_TEST_UIID                (182)


//ps 1 outlet //ota test en, ver < 2.0.9
//#define COLINK_TEST_PID                 "100281057e"
//#define COLINK_TEST_APIKEY              "bc73524b-9805-4846-b539-c604df3e55ac"
//#define COLINK_TEST_CHIPID              "03030d845a875401"
//#define COLINK_TEST_MODEL               "LN-882-PS"//Metered power strip
//#define COLINK_TEST_UIID                (138)

//sw 1 outlet
//#define COLINK_TEST_PID                 "1002ce161b"
//#define COLINK_TEST_APIKEY              "847dae63-af6b-47f1-91d7-3cc84285ede4"
//#define COLINK_TEST_CHIPID              "1002ce161b000001"
//#define COLINK_TEST_MODEL               "LN-2S-SW"//Metered power strip
//#define COLINK_TEST_UIID                (160)

//ps 1 outlet
//#define COLINK_TEST_PID                 "100281057f"
//#define COLINK_TEST_APIKEY              "bc4417a5-380a-4263-942e-827015064448"
//#define COLINK_TEST_CHIPID              "03030d845a875402"
//#define COLINK_TEST_MODEL               "LN-882-PS"//Metered power strip
//#define COLINK_TEST_UIID                (138)

//ps 3 outlet
//#define COLINK_TEST_PID                 "1002810588"
//#define COLINK_TEST_APIKEY              "304e829c-83e6-4f18-b2e8-42287bd7310a"
//#define COLINK_TEST_CHIPID              "03030c845a875402"
//#define COLINK_TEST_MODEL               "LN-882-PS"//Metered power strip
//#define COLINK_TEST_UIID                (140)

//ps 4 outlet
//#define COLINK_TEST_PID                 "10026b37ce"
//#define COLINK_TEST_APIKEY              "6efab394-2113-4302-b065-70d4f9e02a65"
//#define COLINK_TEST_CHIPID              "03020d845a875401"
//#define COLINK_TEST_MODEL               "LN-882-PS"//Metered power strip
//#define COLINK_TEST_UIID                (141)

//onoff 4 outlet
//#define COLINK_TEST_PID                 "1002a9fc63"
//#define COLINK_TEST_APIKEY              "6ce0804a-0382-458f-b929-3448ef2be96a"
//#define COLINK_TEST_CHIPID              "03050d845a875407"
//#define COLINK_TEST_MODEL               "LN-3S-ONOFF"//Metered power strip
//#define COLINK_TEST_UIID                (141)


#define SDK_VERSION		"git-a26d881cb35261b001ed86b1fec75731796e6933"

#ifndef COLINK_MDNS_SUPPORT
#define COLINK_MDNS_SUPPORT         1
#endif

#define LOCAL_IP		"10.10.7.1" //192.168.1.1   10.10.7.1
#define DHCP_IP_START	"10.10.7.100"
#define DHCP_IP_END		"10.10.7.150"

#define BLE_NAME_PRE					("ck_")

#define SOFTAP_NAME_PRE		  			("ITEAD-")
#define SOFTAP_PWD		 				("12345678")

#define COLINK_ID_LEN                   (10 + 1)
#define COLINK_APIKEY_LEN               (36 + 1)
#define COLINK_CHIPID_LEN               (32 + 1)
#define COLINK_MODEL_LEN                (16 + 1)

#define DEVICE_COLINK_ID				{"kv_device_colink_id"}
#define DEVICE_COLINK_APIKEY			{"kv_device_colink_apikey"}
#define DEVICE_COLINK_CHIPID			{"kv_device_colink_chipid"}
#define DEVICE_COLINK_MODEL			    {"kv_device_colink_model"}
#define DEVICE_COLINK_UIID			    {"kv_device_colink_uiid"}
#define DEVICE_COLINK_MDEV_CONFIG       ("kv_device_colink_mdev_config")

#define DEVICE_COLINK_TIMR_NUM  		("kv_device_colink_timer_num")
#define DEVICE_COLINK_PLUG_STATUS  	    ("kv_device_colink_plug_status")
#define DEVICE_COLINK_MENERGY_ALARM     ("kv_device_colink_energy_alarm")
#define DEVICE_COLINK_BL_RATIO          ("kv_device_colink_bl_ratio")
#define DEVICE_COLINK_REMOTE_CTL        ("kv_device_colink_remote_control")
#define DEVICE_COLINK_RF433_LIST        ("kv_device_colink_rf433_list")
#define DEVICE_COLINK_PLUG_MUTEX        ("kv_device_colink_plug_mutex")
#define DEVICE_COLINK_BACK_LIGHT        ("kv_device_colink_back_light")
#define DEVICE_COLINK_SW_MODE           ("kv_device_colink_sw_mode")

//#define DEVICE_COLINK_TIME_ZONE         ("kv_device_colink_time_zone")
//#define DEVICE_COLINK_LED_ONLINE        ("kv_device_colink_led_Online")
#define DEVICE_COLINK_MCU_CFG           ("kv_device_colink_mcu_cfg")

#define DEVICE_CONFIG_PARA  			("kv_device_config_parameter")
#define DEVICE_MATCH_MODE_PARA  		("kv_device_match_mode_parameter")
#define DEVICE_MATCH_STATE              ("kv_device_match_state")
#define	DEVICE_POWERON_SWITCH_COUNT		("kv_device_poweron_switch_count")
#define DEVICE_POWERON_RESET_WITHIN_3S	("kv_device_poweron_reset_within_3s")


#define COLINK_USR_CFG_FLASH_ADDRESS        (USER_SPACE_OFFSET)

//电量需要频繁写入，为了延长flash的使用寿命，使用4个扇区交替使用
#define LIIGHT_ENERGY_FLASH_SECT1           (USER_SPACE_OFFSET + 88 * 1024)
#define LIIGHT_ENERGY_FLASH_SECT2           (USER_SPACE_OFFSET + 92 * 1024)
#define LIIGHT_ENERGY_FLASH_SECT3           (USER_SPACE_OFFSET + 96 * 1024)
#define LIIGHT_ENERGY_FLASH_SECT5           (USER_SPACE_OFFSET + 100 * 1024)
#define LIIGHT_ENERGY_SECT_NUM              (4)

#define LIIGHT_TIMER_FLASH_ADDRESS          (USER_SPACE_OFFSET + 104 * 1024)

#define LIIGHT_INFO_FLASH_ADDRESS           (USER_SPACE_OFFSET + 108 * 1024)

#define LIGHT_SECTOR_SIZE_4KB               (1024 * 4)


#endif /* #ifndef __COLINK_DEFINE_H__ */

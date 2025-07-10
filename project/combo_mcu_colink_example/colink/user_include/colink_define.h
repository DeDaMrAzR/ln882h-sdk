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


#define COLINK_FW_VERSION               "1.0.0"
#define COLINK_HW_VERSION               "1.0.0"
#define COLINK_DEVELOP_MODE             (1)

//my
//#define COLINK_TEST_PID                 "100243eaf6"
//#define COLINK_TEST_APIKEY              "749a8aca-85f7-4f67-a069-a88e4696b9d7"
//#define COLINK_TEST_CHIPID              "03f20d845a8754fe"
//#define COLINK_TEST_MODEL               "LN-882-GL"
//#define COLINK_TEST_UIID                (136)

//my
//#define COLINK_TEST_PID                 "10026b37ce"
//#define COLINK_TEST_APIKEY              "6efab394-2113-4302-b065-70d4f9e02a65"
//#define COLINK_TEST_CHIPID              "03010d845a875401"
//#define COLINK_TEST_MODEL               "LN-882-PS"//power strip
//#define COLINK_TEST_UIID                (141)


//my
#define COLINK_TEST_PID                 "10026b37d3"
#define COLINK_TEST_APIKEY              "bfe85cd9-3abd-4647-b754-ee8c3f5b250e"
#define COLINK_TEST_CHIPID              "03000d845a875401"
#define COLINK_TEST_MODEL               "LN-882-MPS"//Metered power strip
#define COLINK_TEST_UIID                (182)

//my
//#define COLINK_TEST_PID                 "100243eaf6"
//#define COLINK_TEST_APIKEY              "749a8aca-85f7-4f67-a069-a88e4696b9d7"
//#define COLINK_TEST_CHIPID              "03f20d845a8754fe"
//#define COLINK_TEST_MODEL               "LN-882-MPS"//Metered power strip
//#define COLINK_TEST_UIID                (136)




//1#
//#define COLINK_TEST_PID                 "1002467e6b"
//#define COLINK_TEST_APIKEY              "6aefad75-c980-4c98-a3a6-f17e287254ab"
//#define COLINK_TEST_CHIPID              "11f20d845a8754fe"
//2#
//#define COLINK_TEST_PID                 "1002467e6c"
//#define COLINK_TEST_APIKEY              "af083d38-f222-4b45-b0da-86283b51779e"
//#define COLINK_TEST_CHIPID              "22f20d845a8754fe"
//3#
//#define COLINK_TEST_PID                 "1002467e6d"
//#define COLINK_TEST_APIKEY              "ce055f89-ecfe-4321-8ccd-e90352f28ba5"
//#define COLINK_TEST_CHIPID              "33f20d845a8754fe"
//4#
//#define COLINK_TEST_PID                 "1002467e6e"
//#define COLINK_TEST_APIKEY              "8be4b7a1-23bb-4717-af0a-19913f3c6be2"
//#define COLINK_TEST_CHIPID              "44f20d845a8754fe"
//5#
//#define COLINK_TEST_PID                 "1002467e6f"
//#define COLINK_TEST_APIKEY              "724c7b79-bb4e-4000-a2e8-a41702eb46f2"
//#define COLINK_TEST_CHIPID              "55f20d845a8754fe"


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

#define	COLINK_ID_LEN                   (10 + 1)
#define COLINK_APIKEY_LEN               (36 + 1)
#define COLINK_CHIPID_LEN               (32 + 1)
#define	COLINK_MODEL_LEN                (10 + 1)

#define DEVICE_COLINK_ID				{"kv_device_colink_id"}
#define DEVICE_COLINK_APIKEY			{"kv_device_colink_apikey"}
#define DEVICE_COLINK_CHIPID			{"kv_device_colink_chipid"}
#define DEVICE_COLINK_MODEL			    {"kv_device_colink_model"}
#define DEVICE_COLINK_UIID			    {"kv_device_colink_uiid"}
#define DEVICE_COLINK_MDEV_CONFIG       ("kv_device_colink_mdev_config")

#define DEVICE_COLINK_TIMR_NUM  		("kv_device_colink_timer_num")
#define DEVICE_COLINK_PLUG_STATUS  	    ("kv_device_colink_plug_status")
#define DEVICE_COLINK_MENERGY_ALARM     ("kv_device_colink_energy_alarm")
#define DEVICE_COLINK_TIME_ZONE         ("kv_device_colink_time_zone")

#define DEVICE_CONFIG_PARA  			("kv_device_config_parameter")
#define DEVICE_MATCH_MODE_PARA  		("kv_device_match_mode_parameter")
#define DEVICE_MATCH_STATE              ("kv_device_match_state")
#define	DEVICE_POWERON_SWITCH_COUNT		("kv_device_poweron_switch_count")
#define DEVICE_POWERON_RESET_WITHIN_3S	("kv_device_poweron_reset_within_3s")


#define COLINK_LIGHT_CFG_FLASH_ADDRESS      (USER_SPACE_OFFSET)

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

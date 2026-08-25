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

//#define COLINK_BLE_CTRL_EN              (1)


#define COLINK_FW_VERSION               "1.0.2"
#define COLINK_HW_VERSION               "1.0.0"
//#define COLINK_DEVELOP_MODE             (1)

//my
//#define COLINK_TEST_PID                 "100243eaf6"
//#define COLINK_TEST_APIKEY              "749a8aca-85f7-4f67-a069-a88e4696b9d7"
//#define COLINK_TEST_CHIPID              "03f20d845a8754fe"
//#define COLINK_TEST_MODEL               "CK-BL602-W102LG09HS-01"
//#define COLINK_TEST_UIID                (221)

//1#
#define COLINK_TEST_PID                 "1002c1736f"
#define COLINK_TEST_APIKEY              "af6a7fea-80c0-4544-a5a2-207a3e655512"
#define COLINK_TEST_CHIPID              "11f21d845a9756fe"
#define COLINK_TEST_MODEL               "CK-BL602-W102LG09HS-01"
#define COLINK_TEST_UIID                (221)


#define SDK_VERSION		"git-a26d881cb35261b001ed86b1fec75731796e6933"

#ifndef COLINK_MDNS_SUPPORT
#define COLINK_MDNS_SUPPORT         0
#endif

#define LOCAL_IP		"10.10.7.1" //192.168.1.1   10.10.7.1
#define DHCP_IP_START	"10.10.7.100"
#define DHCP_IP_END		"10.10.7.150"

#define BLE_NAME_PAIR_PRE               ("ck_")
#define BLE_NAME_CTL_PRE                ("ckc_")

#define SOFTAP_NAME_PRE		  			("ITEAD-")
#define SOFTAP_PWD		 				("12345678")

#define COLINK_ID_LEN                   (10 + 1)
#define COLINK_APIKEY_LEN               (36 + 1)
#define COLINK_CHIPID_LEN               (32 + 1)
#define COLINK_MODEL_LEN                (32 + 1)

#define DEVICE_COLINK_ID				{"kv_device_colink_id"}
#define DEVICE_COLINK_APIKEY			{"kv_device_colink_apikey"}
#define DEVICE_COLINK_CHIPID			{"kv_device_colink_chipid"}
#define DEVICE_COLINK_MODEL			    {"kv_device_colink_model"}
#define DEVICE_COLINK_UIID			    {"kv_device_colink_uiid"}

#define DEVICE_COLINK_TIMR_NUM  		("kv_device_colink_timer_num")
#define DEVICE_COLINK_LIGHT_STARTUP  	("kv_device_colink_light_startup")
#define DEVICE_COLINK_MDEV_CONFIG       ("kv_device_colink_mdev_config")

#define DEVICE_CONFIG_PARA  			("kv_device_config_parameter")
#define DEVICE_MATCH_MODE_PARA  		("kv_device_match_mode_parameter")
#define DEVICE_MATCH_STATE              ("kv_device_match_state")
#define	DEVICE_POWERON_SWITCH_COUNT		("kv_device_poweron_switch_count")
#define DEVICE_POWERON_RESET_WITHIN_3S	("kv_device_poweron_reset_within_3s")

#define DEVICE_COLINK_MCU_CFG           ("kv_device_colink_mcu_cfg")
#define DEVICE_COLINK_REMOTE_CTL        ("kv_device_colink_remote_ctl")

#define COLINK_USR_CFG_FLASH_ADDRESS        (USER_SPACE_OFFSET)

#define LIIGHT_TIMER_FLASH_ADDRESS          (USER_SPACE_OFFSET + 104 * 1024)

#define LIIGHT_INFO_FLASH_ADDRESS           (USER_SPACE_OFFSET + 108 * 1024)

#define LIGHT_SECTOR_SIZE_4KB               (1024 * 4)


#endif /* #ifndef __COLINK_DEFINE_H__ */

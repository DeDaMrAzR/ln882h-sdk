#ifndef __APP_TYPES_H__
#define __APP_TYPES_H__

#include <stdint.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_SSID_MAX_LEN        (33)
#define APP_PWD_MAX_LEN         (65)
#define APP_TEXT_MAX_LEN        (32)
#define APP_CITY_MAX_LEN        (32)
#define APP_TZ_MAX_LEN          (48)
#define APP_IP_MAX_LEN          (16)

#define APP_SCAN_MAX_ITEMS      (20)
#define APP_WEB_MAX_CONN        (4)
#define APP_WEB_BODY_MAX        (512)
#define APP_WEB_RESP_MAX        (8192)
#define APP_HTTP_RSP_BUF_MAX    (4096)

typedef enum {
    APP_NET_UNCONFIGURED  = 0,
    APP_NET_WEB_CONFIG    = 1,
    APP_NET_CONNECTING    = 2,
    APP_NET_CONNECTED     = 3,
    APP_NET_READY         = 4,
    APP_NET_DISCONNECTED  = 5,
    APP_NET_FAILED        = 6,
} app_net_state_t;

typedef enum {
    APP_WIFI_OK               = 0,
    APP_WIFI_ERR_WRONG_PWD    = 1,
    APP_WIFI_ERR_AP_NOT_FOUND = 2,
    APP_WIFI_ERR_TIMEOUT      = 3,
    APP_WIFI_ERR_REFUSED      = 4,
    APP_WIFI_ERR_NO_IP        = 5,
    APP_WIFI_ERR_PARAM        = 6,
} app_wifi_result_t;

/* AT/URC 协议中的天气现象枚举（接口文档 6.3.3）：
 * MCU 侧按此值映射自己的显示文案，AT 链路上不再出现 UTF-8 中文。
 * 取值已冻结 —— 已交付的 MCU 固件依赖这些数字，后续只能追加、不得改动。
 * （本段为 UTF-8 中文注释：中文注释字节均 >=0x80，ARMCC 按 GBK 解析也
 * 不会吞掉引号/换行等 ASCII 元字符，可安全编译；但字符串字面量仍必须
 * 保持纯 ASCII/八进制转义，见接口文档 13.2。） */
typedef enum {
    APP_WX_UNKNOWN          = 0,   /* 未知/无效：未映射的 WMO 码或 valid=0 */
    APP_WX_SUNNY            = 1,   /* 晴                WMO 0        */
    APP_WX_MOSTLY_SUNNY     = 2,   /* 晴间多云          WMO 1        */
    APP_WX_PARTLY_CLOUDY    = 3,   /* 多云              WMO 2        */
    APP_WX_OVERCAST         = 4,   /* 阴                WMO 3        */
    APP_WX_FOG              = 5,   /* 雾                WMO 45,48    */
    APP_WX_DRIZZLE          = 6,   /* 毛毛雨            WMO 51,53,55 */
    APP_WX_FREEZING_DRIZZLE = 7,   /* 冻毛毛雨          WMO 56,57    */
    APP_WX_RAIN             = 8,   /* 雨                WMO 61,63,65 */
    APP_WX_FREEZING_RAIN    = 9,   /* 冻雨              WMO 66,67    */
    APP_WX_SNOW             = 10,  /* 雪                WMO 71,73,75 */
    APP_WX_SNOW_GRAINS      = 11,  /* 米雪              WMO 77       */
    APP_WX_RAIN_SHOWERS     = 12,  /* 阵雨              WMO 80,81,82 */
    APP_WX_SNOW_SHOWERS     = 13,  /* 阵雪              WMO 85,86    */
    APP_WX_THUNDERSTORM     = 14,  /* 雷阵雨            WMO 95       */
    APP_WX_THUNDER_HAIL     = 15,  /* 雷阵雨伴冰雹      WMO 96,99    */
} app_wx_t;

typedef enum {
    APP_ERR_NONE           =   0,
    APP_ERR_PARAM          =  -1,
    APP_ERR_NO_MEM         =  -2,
    APP_ERR_TIMEOUT        =  -3,
    APP_ERR_NETWORK        =  -4,
    APP_ERR_HTTP_STATUS    =  -5,
    APP_ERR_PARSE          =  -6,
    APP_ERR_NOT_READY      =  -7,
    APP_ERR_STATE          =  -8,
    APP_ERR_STORE          =  -9,
    APP_ERR_SCAN_BUSY      = -10,
} app_err_t;

typedef struct {
    char ssid[APP_SSID_MAX_LEN];
    char pwd [APP_PWD_MAX_LEN];
} app_wifi_cred_t;

typedef struct {
    char     ssid[APP_SSID_MAX_LEN];
    int8_t   rssi;
    uint8_t  channel;
    uint8_t  authmode;
} app_ap_item_t;

typedef struct {
    char     city[APP_CITY_MAX_LEN];
    char     timezone[APP_TZ_MAX_LEN];
    float    lat;
    float    lon;
    int32_t  utc_offset_sec;
    int8_t   tz_hour;
    int8_t   valid;
} app_location_t;

typedef struct {
    char     text[APP_TEXT_MAX_LEN];
    int16_t  temperature;
    uint8_t  humidity;
    uint16_t wind_speed;
    int32_t  weather_code;
    time_t   update_utc;
    uint8_t  valid;
} app_weather_t;

/* One forecast day (today/tomorrow/day-after) for the serial protocol
 * (doc: 串口协议 0x83-0x85). Temps stored in 0.1 C; the wire format
 * carries sign + integer part only. code is an app_wx_t value. */
typedef struct {
    uint8_t  valid;
    uint8_t  code;      /* app_wx_t                            */
    int16_t  t_max;     /* 0.1 C, e.g. 253 = 25.3 C            */
    int16_t  t_min;     /* 0.1 C                               */
} app_wx_day_t;

typedef struct {
    time_t   utc_sec;
    int8_t   tz_hour;
    uint8_t  synced;
} app_time_info_t;

typedef struct {
    app_net_state_t  net_state;
    app_wifi_cred_t  cred;
    char             ip[APP_IP_MAX_LEN];
    int8_t           rssi;
    app_time_info_t  time;
    app_location_t   location;
    app_weather_t    weather;
    uint8_t          webcfg_running;
    uint32_t         webcfg_timeout_sec;
} app_ctx_t;

typedef enum {
    APP_EVT_WIFI_CRED_RECEIVED = 0,
    APP_EVT_WIFI_CONNECT_RESULT,
    APP_EVT_NET_STATE_CHANGED,
    APP_EVT_GOT_IP,
    APP_EVT_STA_RECONNECTED,
    APP_EVT_TIME_SYNCED,
    APP_EVT_LOCATION_READY,
    APP_EVT_WEATHER_UPDATED,
    APP_EVT_HOUR_TICK,
    APP_EVT_WEBCFG_TIMEOUT,
    APP_EVT_AT_REFRESH_REQ,
    APP_EVT_AT_WEBCFG_REQ,
    APP_EVT_AT_FACTORY_REQ,
    APP_EVT_MAX
} app_event_t;

typedef struct {
    app_event_t id;
    union {
        app_wifi_cred_t    cred;
        app_location_t     location;
        app_weather_t      weather;
        app_net_state_t    net_state;
        app_wifi_result_t  wifi_result;
        app_time_info_t    time;
        app_ctx_t          ctx;
        char               ip[APP_IP_MAX_LEN];
        uint32_t           u32;
        uint8_t            u8;
    } u;
} app_msg_t;

#define APP_WEBCFG_EVT_START   (0)
#define APP_WEBCFG_EVT_CRED    (1)
#define APP_WEBCFG_EVT_OK      (2)
#define APP_WEBCFG_EVT_FAIL    (3)
#define APP_WEBCFG_EVT_TIMEOUT (4)

#define APP_TEMP_INVALID       (-999)
#define APP_HUM_INVALID        (255)
#define APP_WIND_INVALID       (65535)

#ifdef __cplusplus
}
#endif

#endif /* __APP_TYPES_H__ */

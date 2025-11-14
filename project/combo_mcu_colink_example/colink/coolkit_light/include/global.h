#ifndef __GLOBAL_H__
#define __GLOBAL_H__

#include <stdint.h>
#include <stdbool.h>

/**
 * @defgroup lightMode
 * @{
 */
#define LIGHT_MODE_WHITE                                        (1)                             /**< "white" */
#define LIGHT_MODE_COLOR                                        (2)                             /**< "color" */
#define LIGHT_MODE_BRIGHT                                       (3)                             /**< "bright" */
#define LIGHT_MODE_GOOD_NIGHT                                   (4)                             /**< "goodNight" */
#define LIGHT_MODE_READ                                         (5)                             /**< "read" */
#define LIGHT_MODE_NIGHT_LIGHT                                  (6)                             /**< "nightLight" */
#define LIGHT_MODE_WORK                                         (7)                             /**< "computer" */
#define LIGHT_MODE_PARTY                                        (8)                             /**< "party" */
#define LIGHT_MODE_LEISURE                                      (9)                             /**< "leisure" */
#define LIGHT_MODE_SOFT                                         (10)                            /**< "soft" */
#define LIGHT_MODE_COLORFUL                                     (11)                            /**< "colorful" */
#define LIGHT_MODE_BRIGHT_CW                                    (12)                            /**< "brightCW" */
#define LIGHT_MODE_GOOD_NIGHT_CW                                (13)                            /**< "goodNightCW" */
#define LIGHT_MODE_READ_CW                                      (14)                            /**< "readCW" */
#define LIGHT_MODE_PARTY_RGB                                    (15)                            /**< "partyRGB" */
#define LIGHT_MODE_LEISURE_RGB                                  (16)                            /**< "leisureRGB" */
#define LIGHT_MODE_SOFT_RGB                                     (17)                            /**< "softRGB" */
#define LIGHT_MODE_COLORFUL_RGB                                 (18)                            /**< "colorfulRGB" */
#define LIGHT_MODE_RHYTHM                                       (19)                            /**< "rhythm" */
#define LIGHT_MODE_TWICE_KEY                                    (20)                            /**< "" */
#define LIGHT_MODE_LIGHT_SMART_DIMMING                          (21)                            /**< "" */
/** @} */

/**
 * @defgroup lightSmartColorChangeMode
 */
#define LIGHT_SMART_TF_STATIC                                   (0x01)                          /* static */
#define LIGHT_SMART_TF_DYNAMIC_GRADUAL_CHANGE                   (0x02)                          /* gradual */
#define LIGHT_SMART_TF_DYNAMIC_RAPID_CHANGE                     (0x03)                          /* rapid */
#define LIGHT_SMART_TF_DYNAMIC_BREATH_CHANGE                    (0x05)                          /* breath*/
#define LIGHT_SMART_TF_DYNAMIC_FLASH_CHANGE                     (0x06)                          /* fllash */
#define LIGHT_SMART_TF_DYNAMIC_STROBE_CHANGE                    (0x07)                          /* strobe */
/** @} */

#define DEVICE_CHANNEL_NUM_MAX                                  (5)                             /**< The maximum number of channels supported by the module */
#define DEVICE_DISABLE                                          (0)
#define DEVICE_ENABLE                                           (1)
#define PWM_COUNTER_RELOAD_VALUE                                (20000)
#define LAN_DECRYPT_BUFFER_SIZE                                 (1024)

/**
 * @defgroup ErrorCode
 * @{
 */
#define ERROR_CODE_SUCCESS                                      (0)                             /**< success */
#define ERROR_CODE_INIIT_FAILED                                 (-1)                            /**< init failed */
#define ERROR_CODE_INIIT_DRIVER_FAILED                          (-2)                            /**< init failed */
#define ERROR_CODE_NOT_AGING                                    (-3)                            /**< no in age test mode */
#define ERROR_CODE_HAD_AGE_PROCESS_1                            (-4)                            /**< process 1 had age */
#define ERROR_CODE_RHYTHM_IDENTIFY_FAILED                       (-5)                            /**< Pulsation function is enabled, instruction recognition failed */
#define ERROR_CODE_PARAM_ERROR                                  (-100)                          /**< param error */
/** @} */

/**
 * @defgroup Device type
 * @{
 */
#define DEVICE_TYPE_CW                                          (0)                             /**< CW */
#define DEVICE_TYPE_CWRGB                                       (1)                             /**< CWRGB */
/** @} */

/**
 * @defgroup Device type
 * @{
 */
#define DEVICE_DRIVER_IIC_SM2135EH                              (1)
#define DEVICE_DRIVER_IIC_SM2135E                               (2)
#define DEVICE_DRIVER_IIC_SM2235EGH                             (3)
#define DEVICE_DRIVER_IIC_BP5758D                               (4)
#define DEVICE_DRIVER_IIC_BP1658CJ                              (5)
#define DEVICE_DRIVER_PWM_02                                    (6)
#define DEVICE_DRIVER_PWM_05                                    (7)
#define DEVICE_DRIVER_NUM_MAX                                   (DEVICE_DRIVER_PWM_05)
/** @} */

/**
 * @defgroup Brightness
 * @{
 */
#define DEVICE_BRIGHTNESS_MIN                                   (1)
#define DEVICE_BRIGHTNESS_MAX                                   (100)
#define DEVICE_BRIGHTNESS_DEFAULT                               (DEVICE_BRIGHTNESS_MAX)         /**< default */
/** @} */

/**
 * @defgroup The default parameter for module initialization
 * @{
 */
#define DEVICE_INIT_TYPE                                        (DEVICE_TYPE_CWRGB)
#define DEVICE_INIT_DRIVER_MODE                                 (DEVICE_DRIVER_PWM_05)
#define DEVICE_INIT_OUTPUT_CHANNEL_1                            ('B')
#define DEVICE_INIT_OUTPUT_CHANNEL_2                            ('G')
#define DEVICE_INIT_OUTPUT_CHANNEL_3                            ('R')
#define DEVICE_INIT_OUTPUT_CHANNEL_4                            ('W')
#define DEVICE_INIT_OUTPUT_CHANNEL_5                            ('C')
#define DEVICE_INIT_PWM_FREQ_CW                                 (8000)
#define DEVICE_INIT_PWM_FREQ_RGB                                (8000)
#define DEVICE_INIT_CURRENT_CW                                  (25)
#define DEVICE_INIT_CURRENT_RGB                                 (14)
#define DEVICE_INIT_WHITE_BALANCE_R                             (100)
#define DEVICE_INIT_WHITE_BALANCE_G                             (100)
#define DEVICE_INIT_WHITE_BALANCE_B                             (100)
#define DEVICE_INIT_BRIGHTNESS_LOW                              (5)
#define DEVICE_INIT_BRIGHTNESS_MAX_CW                           (100)
#define DEVICE_INIT_BRIGHTNESS_MAX_RGB                          (100)
#define DEVICE_INIT_POWER_CW                                    (100)
#define DEVICE_INIT_POWER_RGB                                   (100)
#define DEVICE_INIT_CHANGE_TIME                                 (100)
#define DEVICE_INIT_SLOWLY_ON_TIME                              (100)
#define DEVICE_INIT_SLOWLY_OFF_TIME                             (100)
#define DEVICE_INIT_LED_BEADS_STATUS                            (DEVICE_DISABLE)
#define DEVICE_INIT_LED_BEADS_GAMMA_POINT_CW                    (40)
#define DEVICE_INIT_LED_BEADS_GAMMA_CW                          (35)
#define DEVICE_INIT_LED_BEADS_GAMMA_POINT_RGB                   (40)
#define DEVICE_INIT_LED_BEADS_GAMMA_RGB                         (35)
#define DEVICE_INIT_LOCAL_KEY_STATUS                            (DEVICE_DISABLE)
#define DEVICE_INIT_LOCAL_KEY_GPIO                              (5)                             /**< unused */
#define DEVICE_INIT_LOCAL_KEY_LEVEL                             (0)                             /**< unused */

#define DEVICE_INIT_IIC_GPIO_SCL                                (GPIO_PIN_6)                    /**< IIC SCL GPIO */
#define DEVICE_INIT_IIC_PORT_SCL                                (GPIOA_BASE)                    /**< IIC SCL PORT */
#define DEVICE_INIT_IIC_GPIO_SDA                                (GPIO_PIN_5)                    /**< IIC SDA GPIO */
#define DEVICE_INIT_IIC_PORT_SDA                                (GPIOA_BASE)                    /**< IIC SDA PORT */

// led beads default config
// uint32_t init_led_beads_cw[] = {3222, 3461, 4834700, 4436, 4049, 4302140};
// uint32_t init_led_beads_rgb[] = {6847, 3107, 156060, 2868, 5947, 1490600, 1515, 295, 182010};
/** @} */

typedef struct{
    uint8_t rgb;
    uint8_t cw;
}CurrentConfig;

typedef struct{
    uint32_t rgb;
    uint32_t cw;
}PwmFreqConfig;

typedef struct{
    uint8_t r;
    uint8_t g;
    uint8_t b;
}WhiteBalanceConfig;

typedef struct{
    uint8_t sp_lvl;
    uint8_t sp;
}SpeedMap;

/**
 * pwm frequency-related configuration
 */
typedef struct 
{
    uint32_t cw;
    uint32_t rgb;
}PwmFreq;

/**
 * IIC drive current parameter configuration
 */
typedef struct 
{
    uint32_t cw;
    uint32_t rgb;
}IicCurrent;

/**
 * IIC drive current parameter configuration
 */
typedef struct 
{
    uint8_t scl;
    uint8_t sda;
}IicPin;

/**
 * Set RGB white balance parameters
 */
typedef struct 
{
    uint8_t r;
    uint8_t g;
    uint8_t b;
}WhiteBalance;

/**
 * The maximum brightness supported by the device
 */
typedef struct 
{
    uint8_t cw;
    uint8_t rgb;
}BrightnessMax;

/**
 * rgb led beads config
 */
typedef struct
{
    float red_x;
    float red_y;
    float red_Y;
    float green_x;
    float green_y;
    float green_Y;
    float blue_x;
    float blue_y;
    float blue_Y;
}RgbBeadsConfig;

/**
 * cw led beads config
 */
typedef struct
{
    float cold_x;
    float cold_y;
    float cold_Y;
    float warm_x;
    float warm_y;
    float warm_Y;
}CwBeadsConfig;

/**
 * led beads config
 */
typedef struct 
{
    uint8_t enable;                                                                             /**< It is used to control whether the lamp bead parameter is calibrated when the device is normally dimmed. The music rhythm mode must use the lamp bead parameter */
    float cw_gamma;                                                                             /**< CW channel gamma correction parameters */
    float cw_gamma_point;                                                                       /**< CW channel gamma demarcation point parameters */
    float rgb_gamma;                                                                            /**< RGB channel gamma correction parameters */
    float rgb_gamma_point;                                                                      /**< RGB channel gamma demarcation point parameters */

    RgbBeadsConfig rgb_bead; 
    CwBeadsConfig cw_bead; 
}LedBeads;

/**
 * local key config
 */
typedef struct 
{
    uint8_t enable;                                                                             /**< 1: enable, 0: disable */
    uint8_t io;                                                                                 /**< gpio pin */
    uint8_t level;                                                                              /**< active level */
}LocalKey;

/**
 * Some configurable parameters of the dimmer module
 */
typedef struct 
{
    uint8_t device_type;                                                                        /**< device type: CCW, CWRGB */
    uint8_t driver_mode;                                                                        /**< driver mode: 1-SM2135E, 2-SM2135EH, 3-2PWM, 4-5PWM, 5-BP5758D, 6-SM2235EGH */
    uint8_t output_chl[DEVICE_CHANNEL_NUM_MAX];                                                 /**< Channel x is configured as color x */
    PwmFreq pwm_freq;                                                                           /**< pwm freq : 1000 ~ 16000 Hz, Valid only for pwm drive */
    IicCurrent current;                                                                         /**< Current parameter, valid only for IIC chip drive */
    WhiteBalance white_balance;                                                                 /**< RGB white balance */
    uint8_t low_br;                                                                             /**< min brghtness */
    BrightnessMax max_br;                                                                       /**< max brghtness */
    uint8_t power_cw;                                                                           /**< cw power param */
    uint32_t power_rgb;                                                                         /**< rgb power param */
    uint32_t change_time;                                                                       /**< Light effect switch time */
    uint32_t slowly_on_time;                                                                    /**< slowly on time */
    uint32_t slowly_off_time;                                                                   /**< slowly off time */
    LedBeads led_beads;                                                                         /**< Set bead parameters */
    LocalKey local_key;                                                                         /**< Local key configuration */
    IicPin iic_pin;                                                                             /**< IIC pin configuration */
}CoolkitLightInfo;

typedef struct{
    uint8_t br;
    uint8_t cw;
}WhiteMode;

typedef struct{
    uint8_t set_flag;
    uint8_t br;
    uint8_t r;
    uint8_t g;
    uint8_t b;
}ColorMode;

typedef struct{
    uint8_t set_flag;
    uint8_t br;
    uint8_t cw;
    uint8_t r;
    uint8_t g;
    uint8_t b;
}StaticSceneMode;

typedef struct{
    uint8_t set_flag;
    uint8_t br;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t tf;
    uint8_t sp;
}DynamicSceneMode;

typedef struct{
    struct{
        uint8_t r;
        uint8_t g;
        uint8_t b;
        uint8_t set_flag;
    }rgb_info[8];
}RgbList;

typedef struct{
    uint8_t set_flag;
    uint8_t br;
    uint8_t tf;
    uint8_t sp;
    RgbList list;
}ColorChangeSceneMode;

typedef struct{
    uint8_t tf;
    uint8_t sp_lvl; /* 渐变/跳变模式存储的是速度等级，而呼吸/爆闪/频闪模式存储的是速度 */
}LightSmartMode;

typedef struct 
{
    uint8_t enter_age;
    uint8_t start_age;
    uint8_t aging_time;
}AgeTest;

typedef struct{
    bool set_flag;                                  /**< flag : set this parameter to the factory default parameter or the parameter used */ 
    bool on_off;
    uint8_t mode;
    bool scene_mode_flag;
    WhiteMode white;
    ColorMode color;
    StaticSceneMode bright;
    StaticSceneMode good_night;
    StaticSceneMode read;
    StaticSceneMode night_light;
    StaticSceneMode work;
    DynamicSceneMode party;
    DynamicSceneMode leisure;
    DynamicSceneMode soft;
    DynamicSceneMode colorful;
    StaticSceneMode bright_cw;
    StaticSceneMode good_night_cw;
    StaticSceneMode read_cw;
    ColorChangeSceneMode party_rgb;
    ColorChangeSceneMode leisure_rgb;
    ColorChangeSceneMode soft_rgb;
    ColorChangeSceneMode colorful_rgb;
    ColorMode rhythm;
    LightSmartMode light_smart_rgb;
    AgeTest age_test;
}LightState;

/*******************************************************************************
 * TYPEDEFS
 */
/* 各项灯效流程 */
typedef enum
{
  LIGHT_EFFECT_PAIRING_SLOW_FLASH = 0,            /**< 配对慢闪 */
  LIGHT_EFFECT_PAIRING_FLASH,                     /**< 配对快闪 */
  LIGHT_EFFECT_REMOTE_STUDY_SUCCESS,              /**< 遥控学习成功 */
  LIGHT_EFFECT_DELETE_SCENE,                      /**< 删除情景 */
  LIGHT_EFFECT_FACTORY_MODE,                      /**< 工厂模式 */
  LIGHT_EFFECT_RSSI_LOW,                          /**< 路由器信号rssi值低于-60dbm */
  LIGHT_EFFECT_BEFORE_AGING,                      /**< 老化前，根据五色灯/双色灯会区分流程 */
  LIGHT_EFFECT_AFTER_AGING,                       /**< 老化后，根据五色灯/双色灯会区分流程 */
  LIGHT_EFFECT_CONTINUE_AGING,                    /**< 继续老化，根据五色灯/双色灯会区分流程 */
  LIGHT_EFFECT_IDENTIFY_DEVICE,                   /**< 识别设备 */
  /* 情景模式/自定义模式 */
  LIGHT_EFFECT_SCENE_OR_CUSTOM,                   /**< 使用者可自定义设置灯效相关信息 */
  /* 律动模式 */
  LIGHT_EFFECT_RHYTHM_MODEL,
  /* 开关灯状态 */
  LIGHT_EFFECT_ON,                                /**< 开启 */
  LIGHT_EFFECT_OFF,                               /**< 关闭 */

  /* stop，暂停当前的变化 */
  LIGHT_EFFECT_STOP,
  
  LIGHT_EFFECT_FUNCTION_SET_GRADIENT,               /**< xx 功能设置成功，提示灯效 -- 呼吸 */
  LIGHT_EFFECT_FUNCTION_SET_JUMP,                   /**< xx 功能设置成功，提示灯效 -- 跳变 */
}LightEffectProcess_e;

/* 灯效 变化模式 */
typedef enum 
{
    LIGHT_TF_STATIC_MODE = 1,
    LIGHT_TF_GRADIENT_MODE,
    LIGHT_TF_JUMP_MODE,
    LIGHT_TF_LIGHT_MODE,
    LIGHT_TF_BREATH_MODE,
    LIGHT_TF_FLASH_MODE,
    LIGHT_TF_STROBE_MODE,
}LightEffectChange_e;

#endif /**< __GLOBAL_H__*/

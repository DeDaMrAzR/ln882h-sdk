#ifndef _COOLKIT_LIGHT_H__
#define _COOLKIT_LIGHT_H__
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>

#include "global.h"
#include "app_rhythm.h"

#include "utils/debug/log.h"
#include "hal/hal_gpio.h"
#include "osal/osal.h"

#include "ln_flash.h"
#include "ln_timer.h"
#include "ln_uart.h"
#include "ln_encrypt.h"

/**
 * @brief LAN data decryption
 * 
 * @param encrypt_iv : Encrypted iv
 * @param encrypt_data : Encrypted data
 * @param apikey : device apikey
 * @param decrypt_data : Decrypted data
 * 
 * @return ErrorCode 
 */
uint8_t coolkitLightLanDecrypt(uint8_t * encrypt_iv, uint8_t * encrypt_data, uint8_t * apikey, uint8_t * decrypt_data);

/**
 * @brief Set the prompt light effect of the lamp
 * 
 * @param effect : light effect @LightEffectProcess_e 
 *                              LIGHT_EFFECT_PAIRING_SLOW_FLASH
 *                              LIGHT_EFFECT_REMOTE_STUDY_SUCCESS
 *                              LIGHT_EFFECT_DELETE_SCENE
 *                              LIGHT_EFFECT_FUNCTION_SET_GRADIENT,
 *                              LIGHT_EFFECT_FUNCTION_SET_JUMP
 * @return ErrorCode 
 */
uint8_t coolkitLightSetHintEffect(uint8_t effect);

/**
 * @brief Start Factory test Process 2(finished product)
 * 
 * @param none 
 * @return int8_t 
 */
int8_t coolkitLightStartFactoryProcess2(void);

/**
 * @brief Low signal in production and measurement process(finished product)
 * 
 * @return ErrorCode 
 */
int8_t coolkitLightAgeTestRssiLow(void);

/**
 * @brief 
 * 
 * @param none 
 * @return int8_t 
 */
int8_t coolkitLightIsInAgingTest(void);

/**
 * @brief Start Factory test Process 1，aging test(finished product)
 * 
 * @param none 
 * @return ErrorCode 
 */
int8_t coolkitLightStartFactoryProcess1AndAgingTest(void);

/**
 * @brief The device enters the factory mode and outputs according to the factory light effect(semi-finished product)
 * 
 * @param none 
 * @return ErrorCode 
 */
int8_t coolkitLightEnterFactoryMode(void);

/**
 * @brief Delete all configurations and restore the device to factory defaults
 * 
 * @param none 
 * @return ErrorCode 
 */
int8_t coolkitLightSetDefault(void);

/**
 * @brief The light effect is set to light rhythm mode
 * 
 * @param br : brightness
 * @param r : red
 * @param g : green
 * @param b : blue
 * @return ErrorCode 
 */
int8_t coolkitLightSetRhythmMode(uint8_t br, uint8_t r, uint8_t g, uint8_t b);

/**
 * @brief The light effect is set to color change mode
 * 
 * @param scene : color change mode @lightMode(LIGHT_MODE_PARTY_RGB, LIGHT_MODE_LEISURE_RGB, LIGHT_MODE_SOFT_RGB, LIGHT_MODE_COLORFUL_RGB)
 * @param br : brightness
 * @param tf : Color conversion mode, @ Static, gradient, jump
 * @param sp : conversion rate, @ 1 ~ 100
 * @param rgb_list  : List of colors to be changed
 * @return ErrorCode 
 */
int8_t coolkitLghtSetColorChangeSceneMode(uint8_t scene, uint8_t br, uint8_t tf, uint8_t sp, RgbList rgb_list);

/**
 * @brief The light effect is set to a dynamic situation
 * 
 * @param scene : a dynamic scene @lightMode(LIGHT_MODE_PARTY, LIGHT_MODE_LEISURE, LIGHT_MODE_SOFT, LIGHT_MODE_COLORFUL)
 * @param br : brightness
 * @param r : red
 * @param g : green
 * @param b : blue
 * @param tf : Color conversion mode, @ Static, gradient, jump
 * @param sp : conversion rate, @ 1 ~ 100
 * @return ErrorCode 
 */
int8_t coolkitLightSetDynamicSceneMode(uint8_t scene, uint8_t br, uint8_t r, uint8_t g, uint8_t b, uint8_t tf, uint8_t sp);

/**
 * @brief The light effect switches to a static scene
 * 
 * @param scene : a static scene @lightMode(LIGHT_MODE_BRIGHT, LIGHT_MODE_GOOD_NIGHT, LIGHT_MODE_READ, LIGHT_MODE_NIGHT_LIGHT
 *                                          LIGHT_MODE_WORK, LIGHT_MODE_BRIGHT_CW, LIGHT_MODE_GOOD_NIGHT_CW, LIGHT_MODE_READ_CW)
 * @param br : brightness
 * @param cw : color temperature
 * @return ErrorCode 
 */
int8_t coolkitLightSetStaticSceneMode(uint8_t scene, uint8_t br, uint8_t cw);

/**
 * @brief The light mode switches to color light
 * 
 * @param br : brightness
 * @param r : red
 * @param g : green
 * @param b : blue
 * @return ErrorCode 
 */
int8_t coolkitLightSetColorMode(uint8_t br, uint8_t r, uint8_t g, uint8_t b);

/**
 * @brief The light mode switches to white light
 * 
 * @param br : brightness
 * @param cw : color temperature
 * @return ErrorCode 
 */
int8_t coolkitLightSetWhiteMode(uint8_t br, uint8_t cw);

/**
 * @brief Set switch state
 * 
 * @par describe：
 * 
 * @param onoff : switch state
 * @return ErrorCode 
 */
int8_t coolkitLightSetOnoff(uint8_t onoff);

/**
 * @brief Obtain the operating parrameters of the dimmer module
 * 
 * @param state : light state struct
 * @return ErrorCode 
 */
int8_t coolkitLightGetState(LightState * state);

/**
 * @brief Coolkit dimming module initialization
 * 
 * @par describe：
 * Initialize the dimmer module, and the user can choose the function as required
 * 
 * @param light_info : Dimming configuration parameters
 * @return ErrorCode 
 */
int8_t coolkitLghtInit(CoolkitLightInfo light_info);

/**
 * @brief Coolkit dimmer module deinitialization
 * 
 * @par describe：
 * 
 * @param None
 * @return ErrorCode 
 */
int8_t coolkitLghtDeinit(void);

#endif /**< _COOLKIT_LIGHT_H__ */

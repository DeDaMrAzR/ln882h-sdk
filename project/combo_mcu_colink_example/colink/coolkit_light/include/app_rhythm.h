#ifndef __APP_RHYTHM_H__
#define __APP_RHYTHM_H__
#include <stdint.h>
#include <stdbool.h>
#include "global.h"

/**
 * @brief Obtain parameters related to the current rhythm
 * 
 * @param onoff  : rhythm onoff
 * @param token : rhythm token
 * @param rid : rhythm rid
 */
void coolkitLightRhythmStateGet(uint8_t * onoff, uint32_t * token, uint8_t * rid);

/**
 * @brief Updated color parameters under rhythmc mode
 * 
 * @param token : rhythm token
 * @param rid : rhythm rid
 * @param cd : rhythm color group
 * 
 * @return ErrorCode 
 */
int8_t coolkitLightRhythmUpdate(uint32_t token, uint8_t rid, uint16_t * cd);

/**
 * @brief Turn on rhythmic mode
 * 
 * @param token : rhythm token
 * @param rid : rhythm rid
 * 
 * @return ErrorCode 
 */
int8_t coolkitLightRhythmStart(uint32_t token, uint8_t rid);

/**
 * @brief Turn off rhythmic mode f enabled
 * 
 * @param None 
 * 
 * @return ErrorCode 
 */
int8_t coolkitLightRhythmStop(void);

/**
 * @brief Rhythmic device identification. 
 * The matching device performs the corresponding lighting effect
 * 
 * @return int8_t 
 */
int8_t coolkitLightRhythmIdentify(void);

#endif /**< __APP_RHYTHM_H__ */

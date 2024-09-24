#ifndef __LN_TIMER_H__
#define __LN_TIMER_H__
#include <stdint.h>

/**
 * @brief create one timer
 * 
 * @param cb : callback function
 * @param cycle_period : time
 * @return int8_t 
 */
int8_t lnTimerCreate(void * cb, uint32_t cycle_period);

/**
 * @brief start one timer
 * 
 * @param none
 * @return int8_t 
 */
int8_t lnTimerStart(void);

/**
 * @brief stop one timer
 * 
 * @param none
 * @return int8_t 
 */
int8_t lnTimerStop(void);

/**
 * @brief delay some time
 * 
 * @param ms 
 */
void lnDelayMs(uint32_t ms);


#endif /**< __LN_TIMER_H__ */

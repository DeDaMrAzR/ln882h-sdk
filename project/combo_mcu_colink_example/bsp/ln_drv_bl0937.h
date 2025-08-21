#ifndef __LN_DRV_BL0937_H__
#define __LN_DRV_BL0937_H__

#include "stdint.h"
// Maximum pulse with in microseconds
// If longer than this pulse width is reset to 0
// This value is purely experimental.
// Higher values allow for a better precission but reduce sampling rate
// and response speed to change
// Lower values increase sampling rate but reduce precission
// Values below 0.5s are not recommended since current and voltage output
// will have no time to stabilise
#define PULSE_TIMEOUT       (2000000)


// CF1 mode
typedef enum {
    MODE_CURRENT = 0,
    MODE_VOLTAGE
} bl0937_mode_t;

// CF1 mode
typedef struct {
    uint64_t _v_ratio;
    uint64_t _c_ratio;
    uint64_t _p_ratio;
    uint64_t _e_ratio;
} bl0937_ratio_t;


int bl0937_getCurrent(void);
int bl0937_getVoltage(void);
int bl0937_getActivePower(void);
uint64_t bl0937_getEnergy(void);
void bl0937_resetEnergy(unsigned int energy);
void bl0937_init(uint8_t cf_pin, uint8_t cf1_pin, uint8_t sel_pin, uint8_t mode);
void bl0937_timestamp_us_init(void);
void bl0937_ratio_set(bl0937_ratio_t ratio);
void bl0937_ratio_get(bl0937_ratio_t *ratio);
int bl0937_ratio_check(void);

#endif

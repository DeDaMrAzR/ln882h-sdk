#ifndef __LN_FLASH_H__
#define __LN_FLASH_H__

#include <stdio.h>
#include <stdint.h>

int8_t lnFlashReadData(uint8_t * data, uint32_t len);

int8_t lnFlashWriteData(uint8_t * data, uint32_t len);

void lnFlashInit(void);

void lnFlashDeinit(void);



#endif /**< __LN_FLASH_H__ */

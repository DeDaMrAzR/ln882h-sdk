#include "ln_flash.h"
#include "utils/debug/log.h"
#include "hal/hal_flash.h"
#include "flash_partition_table.h"

#define LIIGHT_INFO_FLASH_ADDRESS           (USER_SPACE_OFFSET + 108 * 1024)
#define LIGHT_SECTOR_SIZE_4KB               (1024 * 4)

int8_t lnFlashReadData(uint8_t * data, uint32_t len)
{
    if (data == NULL)
    {
        return -1;
    }

#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
    hal_flash_read_by_cache(LIIGHT_INFO_FLASH_ADDRESS, len, data);
#else
    hal_flash_read(LIIGHT_INFO_FLASH_ADDRESS, len, data);
#endif

    return 0;
}

int8_t lnFlashWriteData(uint8_t * data, uint32_t len)
{
    if (data == NULL)
    {
     return -1;
    }

    hal_flash_erase(LIIGHT_INFO_FLASH_ADDRESS, LIGHT_SECTOR_SIZE_4KB);
    return hal_flash_program(LIIGHT_INFO_FLASH_ADDRESS, len, (uint8_t *)data);
}

void lnFlashInit(void)
{
    // hal_flash_init();
    
    // LOG(LOG_LVL_INFO, "flash id : %d\r\n", hal_flash_read_id());
    
    // flash_cache_disable();
}

void lnFlashDeinit(void)
{
    // hal_flash_deinit();
}


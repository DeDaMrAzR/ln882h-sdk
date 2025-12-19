/**
 * @file fal_flash_port.c
 * @author BSP Team.
 * @brief 
 * @version 0.1
 * @date 2025-12-17
 * 
 * Copyright (c) 2025 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */

#include <fal.h>
#include "hal/hal_flash.h"

static int init(void)
{
    /* do nothing now */
}

static int read(long offset, uint8_t *buf, size_t size)
{
#if (defined(FLASH_XIP) && (FLASH_XIP == 1))
    return hal_flash_read_by_cache(offset, size, buf);
#else
    return hal_flash_read(offset, size, buf);
#endif
    return size;
}

static int write(long offset, const uint8_t *buf, size_t size)
{
    hal_flash_program(offset, size, (uint8_t*)buf);
    return size;
}

static int erase(long offset, size_t size)
{
    hal_flash_erase(offset, size);
    return size;
}

struct fal_flash_dev ln882h_onchip_flash =
{
    .name       = "ln882h_onchip",
    .addr       = 0,
    .len        = FALSH_SIZE_MAX,
    .blk_size   = FALSH_SIZE_4K,
    .ops        = {init, read, write, erase},
    .write_gran = 8
};

void fla_flash_port_init(uint32_t startAddr, uint32_t endAddr)
{
	extern struct fal_partition partition_table_def[1];
	partition_table_def[0].offset = startAddr;
	partition_table_def[0].len    = endAddr - startAddr;
}
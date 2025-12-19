/**
 * @file fla_cfg.h
 * @author BSP Team.
 * @brief 
 * @version 0.1
 * @date 2025-12-17
 * 
 * Copyright (c) 2025 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */
#ifndef _FAL_CFG_H_
#define _FAL_CFG_H_


#define NOR_FLASH_DEV_NAME             "ln882h_onchip"

/* ===================== Flash device Configuration ========================= */
extern struct fal_flash_dev ln882h_onchip_flash;

/* flash device table */
#define FAL_FLASH_DEV_TABLE                                          \
{                                                                    \
    &ln882h_onchip_flash,                                           \
}
/* ====================== Partition Configuration ========================== */
#define FAL_PART_HAS_TABLE_CFG
#ifdef FAL_PART_HAS_TABLE_CFG
/* partition table */
#define FAL_PART_TABLE     {    {FAL_PART_MAGIC_WORD,     "flash",     NOR_FLASH_DEV_NAME,    0,   8*1024, 0},}
#endif /* FAL_PART_HAS_TABLE_CFG */

#endif /* _FAL_CFG_H_ */


/**
 * @file   liteosm_cpuusage.h
 * @brief  CPU usage accessor for the LiteOS-M OSAL adapter (stub).
 *         Copyright (C) LightningSemi. Adapted for OpenHarmony LiteOS-M port.
 */
#ifndef _LITEOSM_CPUUSAGE_H__
#define _LITEOSM_CPUUSAGE_H__

#include "./LiteOS_M_Adapter/liteosm_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CALCULATION_PERIOD    1000

/* Defined in liteosm_common.c; returns 0 until wired to LOS task runtime stats. */
uint16_t osGetCPUUsage(void);

#ifdef __cplusplus
}
#endif
#endif /* _LITEOSM_CPUUSAGE_H__ */

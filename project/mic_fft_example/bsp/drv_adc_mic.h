/**
 * @file    drv_adc_mic.h
 * @author  BSP Team.
 * @brief 
 * @version 0.1
 * @date    2024-09-21
 * 
 * @copyright Copyright (c) 2024 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */


#ifndef __DRV_ADC_MIC_H__
#define __DRV_ADC_MIC_H__

#include "ln_types.h"
#include <stdbool.h>

#define ADC_POINT_NUM    2048//1024

void     drv_adc_mic_init(void);

void     drv_adc_mic_wait_sem(void);
void     drv_adc_mic_release_sem(void);

uint32_t drv_adc_mic_sample(float **data_buff);
float   *drv_adc_mic_buff_addr_get(void);

#endif //__DRV_ADC_MIC_H__

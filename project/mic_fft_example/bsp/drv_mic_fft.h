/**
 * @file    drv_mic_fft.h
 * @author  BSP Team.
 * @brief 
 * @version 0.1
 * @date    2026-4-10
 * 
 * @copyright Copyright (c) 2026 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */

#ifndef __DRV_MIC_FFT_H__
#define __DRV_MIC_FFT_H__

#include "ln_types.h"
#include <stdbool.h>

/* 初始化，推荐参数：(OS_PRIORITY_BELOW_NORMAL, 1200) */
void    mic_fft_init(uint32_t task_priority, uint32_t task_stack_size); 

/* fft任务初始化之后，默认是start状态  stop可以停止fft任务采集ADC以及fft处理 */
void    mic_fft_convert_start(void);
void    mic_fft_convert_stop(void);


/* 获取FFT结果，低频、中频、高频，推荐100ms调用一次接口 */
/*
 * mic_fft_result_get() retrieves the latest FFT results for low, mid, and high frequency bands.
 * Parameters:
 *   - val_l: Pointer to store the low frequency magnitude result.
 *   - val_m: Pointer to store the mid frequency magnitude result.
 *   - val_h: Pointer to store the high frequency magnitude result.
 * The values are updated by the FFT task and represent the maximum magnitude in their respective frequency bands since the last retrieval.
 */
void    mic_fft_result_get(uint16_t *val_l, uint16_t *val_m, uint16_t *val_h);


/* 设置FFT低中高截止频率范围 (unit: Hz) min:70Hz, max:8000Hz, (min_freq < l_req < m_req < h_req) */
/* 此接口可以不调用，内部默认值：min_freq=70Hz, l_freq=800Hz, m_freq=2800Hz, h_freq=7500Hz */
/*
 * mic_fft_freq_set() sets the cutoff frequencies for the low, mid, and high frequency bands used in the FFT analysis.
 * Parameters:
 *   - min_freq: Hz.
 *   - l_freq:   Hz.
 *   - m_freq:   Hz.
 *   - h_freq:   Hz.
 * Returns:
 *   - 0 on success (valid frequency settings)
 *   - -1 on failure (invalid frequency settings)
 */
int     mic_fft_freq_set(uint16_t min_freq, uint16_t l_freq, uint16_t m_freq, uint16_t h_freq);


/* 使能后在mic_fft_task_entry中打印低中高 各频段FFT最大幅值，默认关闭 */
void    mic_fft_print_l_m_h_values_enable(bool enable); 

#endif //__DRV_MIC_FFT_H__

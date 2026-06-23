#include "hal/hal_adc.h"
#include "drv_adc_measure.h"
#include "osal/osal.h"

void drv_adc_init(void)
{
#if defined(__CONFIG_CPU_80MHZ) && (__CONFIG_CPU_80MHZ)
  #define ADC_PRESC    (0x7F)
#else
  #define ADC_PRESC    (0xFF)
#endif

    adc_init_t_def adc_init;

    memset(&adc_init, 0, sizeof(adc_init_t_def));
    adc_init.adc_ch        = ADC_CH0;
    adc_init.adc_conv_mode = ADC_CONV_MODE_CONTINUE;
    adc_init.adc_presc     = ADC_PRESC;//0xFF;
    adc_init.adc_ov_smp_ratio    = ADC_OVER_SAMPLING_RATIO_X2;
    adc_init.adc_ov_smp_ratio_en = ADC_OVER_SAMPLING_EN_STATUS_BIT0;
    hal_adc_init(ADC_BASE, &adc_init);
        
    hal_adc_en(ADC_BASE, HAL_ENABLE);
    
    hal_adc_start_conv(ADC_BASE);
}

uint16_t drv_adc_read(uint8_t ch)
{
extern void drv_adc_mic_wait_sem();
extern void drv_adc_mic_release_sem();
    drv_adc_mic_wait_sem();
    *((uint32_t*)(0x4000081c)) &= ~0xE00;
    OS_MsDelay(50);
    
    uint16_t read_adc = 0;

    while(hal_adc_get_conv_status(ADC_BASE, (adc_ch_t)ch) == 0); 
    
    read_adc = hal_adc_get_data(ADC_BASE, (adc_ch_t)ch);
    
    hal_adc_clr_conv_status(ADC_BASE, (adc_ch_t)ch);
    drv_adc_mic_release_sem();
    return read_adc;
}

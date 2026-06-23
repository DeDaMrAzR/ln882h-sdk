#include "drv_adc_mic.h"

#include "utils/debug/log.h"
#include "osal/osal.h"

#include "hal/hal_adc.h"
#include "hal/hal_gpio.h"
#include "hal/hal_dma.h"

static OS_Semaphore_t read_adc_sem = {.handle = NULL};
static float fft_buff[ADC_POINT_NUM + 2];  // (大小为FFT_SIZE + 2（包含实部和虚部））

 #define ADC_PIN_A0
// #define ADC_PIN_A1
// #define ADC_PIN_A4
// #define ADC_PIN_A1
// #define ADC_PIN_B3
// #define ADC_PIN_B4
// #define ADC_PIN_B5
#if defined(ADC_PIN_A0)
    #define ADC_DATA_REG    ADC_DATA_REG_2
    #define ADC_CH          ADC_CH2
    #define ADC_OVER_SAMPL  ADC_OVER_SAMPLING_EN_STATUS_BIT2
    #define ADC_IT_FLAG_EOC ADC_IT_FLAG_EOC_2
    #define GPIO_PIN        GPIO_PIN_0
    #define GPIO_BASE       GPIOA_BASE
#elif defined(ADC_PIN_A1)
    #define ADC_DATA_REG    ADC_DATA_REG_3
    #define ADC_CH          ADC_CH3
    #define ADC_OVER_SAMPL  ADC_OVER_SAMPLING_EN_STATUS_BIT3
    #define ADC_IT_FLAG_EOC ADC_IT_FLAG_EOC_3
    #define GPIO_PIN        GPIO_PIN_1
    #define GPIO_BASE       GPIOA_BASE
#elif defined(ADC_PIN_A4)
    #define ADC_DATA_REG    ADC_DATA_REG_4
    #define ADC_CH          ADC_CH4
    #define ADC_OVER_SAMPL  ADC_OVER_SAMPLING_EN_STATUS_BIT4
    #define ADC_IT_FLAG_EOC ADC_IT_FLAG_EOC_4
    #define GPIO_PIN        GPIO_PIN_4
    #define GPIO_BASE       GPIOA_BASE
#elif defined(ADC_PIN_B3)
    #define ADC_DATA_REG    ADC_DATA_REG_5
    #define ADC_CH          ADC_CH5
    #define ADC_OVER_SAMPL  ADC_OVER_SAMPLING_EN_STATUS_BIT5
    #define ADC_IT_FLAG_EOC ADC_IT_FLAG_EOC_5
    #define GPIO_PIN        GPIO_PIN_3
    #define GPIO_BASE       GPIOB_BASE
#elif defined(ADC_PIN_B4)
    #define ADC_DATA_REG    ADC_DATA_REG_6
    #define ADC_CH          ADC_CH6
    #define ADC_OVER_SAMPL  ADC_OVER_SAMPLING_EN_STATUS_BIT6
    #define ADC_IT_FLAG_EOC ADC_IT_FLAG_EOC_6
    #define GPIO_PIN        GPIO_PIN_4
    #define GPIO_BASE       GPIOB_BASE
#elif defined(ADC_PIN_B5)
    #define ADC_DATA_REG    ADC_DATA_REG_7
    #define ADC_CH          ADC_CH7
    #define ADC_OVER_SAMPL  ADC_OVER_SAMPLING_EN_STATUS_BIT7
    #define ADC_IT_FLAG_EOC ADC_IT_FLAG_EOC_7
    #define GPIO_PIN        GPIO_PIN_5
    #define GPIO_BASE       GPIOB_BASE
#else
    #error "Please define ADC_PIN_A0 or ADC_PIN_A1 or ADC_PIN_A4 or ADC_PIN_B3 or ADC_PIN_B4 or ADC_PIN_B5"
#endif

void drv_adc_mic_init(void)
{
#if defined(__CONFIG_CPU_80MHZ)
  #define ADC_PRESC    (0x7F)
#else
  #define ADC_PRESC    (0xFF)
#endif

    adc_init_t_def adc_init;
    memset(&adc_init, 0, sizeof(adc_init_t_def));
    adc_init.adc_ch              = ADC_CH;
    adc_init.adc_conv_mode       = ADC_CONV_MODE_CONTINUE;
    adc_init.adc_presc           = ADC_PRESC;//0xFF; //40000000/2/2/2/256=19.6KHz  (ovse=5 chsel=5 ovsr=0   40M/2/2/3/256=13KHz)
    adc_init.adc_ov_smp_ratio    = ADC_OVER_SAMPLING_RATIO_X2;
    adc_init.adc_ov_smp_ratio_en = ADC_OVER_SAMPL;
    hal_adc_init(ADC_BASE, &adc_init);
    hal_adc_en(ADC_BASE, HAL_ENABLE);
    hal_adc_start_conv(ADC_BASE);
    hal_adc_it_cfg(ADC_BASE, ADC_IT_FLAG_EOC, HAL_ENABLE);  
    hal_gpio_pin_mode_set(GPIO_BASE, GPIO_PIN, GPIO_MODE_ANALOG);  

    /* init the adc dma */
    dma_init_t_def dma_init;
    memset(&dma_init, 0, sizeof(dma_init));
    dma_init.dma_mem_addr   = (uint32_t)0;          //设置DMA内存地址
    dma_init.dma_data_num   = 0;                    //设置DMA传输次数
    dma_init.dma_dir        = DMA_READ_FORM_P;      //设置DMA方向
    dma_init.dma_mem_inc_en = DMA_MEM_INC_EN;       //设置DMA内存是否增长
    dma_init.dma_mem_size   = DMA_MEM_SIZE_32_BIT;  //配置内存地址位宽
    dma_init.dma_p_size     = DMA_P_SIZE_32_BIT;    //配置外设地址位宽
    dma_init.dma_p_addr     = ADC_DATA_REG;
    hal_dma_init(DMA_CH_7, &dma_init);
    hal_adc_en(ADC_BASE, HAL_ENABLE);
    hal_adc_dma_en(ADC_BASE, HAL_ENABLE);
    hal_dma_en(DMA_CH_7, HAL_DISABLE);
    LOG(LOG_LVL_INFO, "[%s:%d] ADC/DMA init successful!\r\n", __func__, __LINE__);

    OS_SemaphoreCreateBinary(&read_adc_sem);
    OS_SemaphoreRelease(&read_adc_sem);
}

void drv_adc_mic_dma_start(void) {
    hal_dma_en(DMA_CH_7, HAL_DISABLE);
    hal_dma_set_mem_addr(DMA_CH_7, (uint32_t)fft_buff); //设置DMA内存地址
    hal_dma_set_data_num(DMA_CH_7, ADC_POINT_NUM);
    hal_dma_en(DMA_CH_7, HAL_ENABLE);
}

void drv_adc_mic_dma_stop(void) {
    hal_dma_en(DMA_CH_7, HAL_DISABLE);
}

uint8_t drv_adc_mic_dma_wait(void) {
    return ((hal_dma_get_data_num(DMA_CH_7) == 0) ? 1 : 0);
}

void drv_adc_mic_wait_sem(void) {
    if (read_adc_sem.handle == NULL) { return; }
    OS_SemaphoreWait(&read_adc_sem, OS_SEMAPHORE_MAX_COUNT);
}

void drv_adc_mic_release_sem(void) {
    if (read_adc_sem.handle == NULL) { return; }
    OS_SemaphoreRelease(&read_adc_sem);
}

float *drv_adc_mic_buff_addr_get(void) {
    return &fft_buff[0];
}

uint32_t drv_adc_mic_sample(float **data_buff)
{
    // uint32_t time1 = 0, time2 = 0, time3 = 0;
    drv_adc_mic_wait_sem();
    if ((*((uint32_t*)(0x4000081c)) & 0xE00) == 0) {
        *((uint32_t*)(0x4000081c)) |= 0xE00;
        OS_MsDelay(60);
    }

    // time1 = OS_GetTicks();
    drv_adc_mic_dma_start();
    while(!drv_adc_mic_dma_wait()) OS_MsDelay(20);
    drv_adc_mic_dma_stop();
    // time2 = OS_GetTicks();
    drv_adc_mic_release_sem();

    for (uint16_t i = 0; i < ADC_POINT_NUM; i++) {
        uint32_t *val = (uint32_t *)&fft_buff[i];
        // LOG(LOG_LVL_INFO, "mag: %d\r\n", *val);
        fft_buff[i] = (float)(*val);
    }

    // time3 = OS_GetTicks();
    // LOG(LOG_LVL_INFO, "time: %d,%d\r\n", (time2-time1), (time3-time2));

    *data_buff = &fft_buff[0];
    return sizeof(fft_buff);
}

#include "drv_adc_mic.h"
#include "arm_math.h"

#include "osal/osal.h"
#include "utils/debug/log.h"
#include "utils/debug/ln_assert.h"


#if (defined(__GNUC__) && !defined(__ARMCC_VERSION)) /* GCC */
  #define LIB_COMPILER " [GCC]"
#elif defined(__CC_ARM) || (defined(__ARMCC_VERSION) && (__ARMCC_VERSION >= 6010050)) /* ARMCC */
  #define LIB_COMPILER " [ARMCC]"
#endif
#define LIB_GIT_INFO "gitlab_mic_fft:70753899"
#define MIC_FFT_VER  "1.0.1" 

static OS_Semaphore_t adc_fft_run_sem  = {.handle = NULL};
static uint16_t g_fft_mag[4] = {0}; // 0:低频幅值，1:中频幅值，2:高频幅值，3:全频幅值
static uint32_t fft_run_wait_time = 5;
static bool     print_l_m_h_values = false;

#define FFT_SIZE                    ADC_POINT_NUM    // FFT 的大小（必须是2的幂）
#define FFT_MAG_LEN                 (FFT_SIZE/2 + 1) // 1025

static arm_rfft_fast_instance_f32 S; // RFFT结构体
static float32_t * fft_buff = NULL;  //[FFT_SIZE + 2];  // 输入和输出缓冲区，大小为FFT_SIZE + 2（包含实部和虚部）

void mic_fft_convert_start(void) {
    memset(g_fft_mag, 0, sizeof(g_fft_mag));

    fft_run_wait_time = 5;
    if (adc_fft_run_sem.handle != NULL) {
        OS_SemaphoreRelease(&adc_fft_run_sem);
    }
}

void mic_fft_convert_stop(void) {
    memset(g_fft_mag, 0, sizeof(g_fft_mag));
    fft_run_wait_time = OS_WAIT_FOREVER;
}

void mic_fft_result_get(uint16_t *val_l, uint16_t *val_m, uint16_t *val_h) {
    *val_l = g_fft_mag[0];
    *val_m = g_fft_mag[1];
    *val_h = g_fft_mag[2];
}

static void amp_compress_smooth_f32(float32_t *pSrc, float32_t *pDst, uint32_t len)
{
    // 输入输出范围
    #define IN_MIN             1.0f
    #define IN_MAX             2048.0f
    #define OUT_MIN            1.0f
    #define OUT_MAX            512.0f

    // 分段阈值
    #define SEG1_END_X         150.0f  // 第一段结束X
    #define SEG2_END_X         300.0f  // 第二段结束X
    #define SEG1_END_Y         120.0f  // 第一段结束Y(150*0.8)
    #define SEG2_END_Y         210.0f  // 第二段结束Y(300*0.7)

    // 线性映射系数
    // 第二段映射系数：(210-120)/(300-150) = 0.6
    #define SEG2_SCALE         0.6f
    // 第三段映射系数：(512-210)/(2048-300) = 302/1748 ≈ 0.1728f
    #define SEG3_SCALE         0.1728f

    float32_t x, y;
    for (uint32_t i = 0; i < len; i++)
    {
        x = pSrc[i];                            // 读取原始幅值（DSP标量函数，防异常）
        arm_clip_f32(&x, &x, IN_MIN, IN_MAX, 1);// 限制输入范围 1~2048（CMSIS-DSP 限幅函数）

        if (x <= SEG1_END_X) {                       // 第一段：1~150 → ×0.8
            arm_scale_f32(&x, 0.8f, &y, 1);
        } else if (x <= SEG2_END_X) {                // 第二段：150~300 → 平滑映射 120 → 210（无倒挂，单调递增）
            arm_offset_f32(&x, -SEG1_END_X, &y, 1);  // x - 150
            arm_scale_f32(&y, SEG2_SCALE, &y, 1);    // ×0.6
            arm_offset_f32(&y, SEG1_END_Y, &y, 1);   // +120
        } else {                                     // 第三段：300~2048 → 平滑映射 210 → 512（无倒挂，单调递增）
            arm_offset_f32(&x, -SEG2_END_X, &y, 1);  // x - 300
            arm_scale_f32(&y, SEG3_SCALE, &y, 1);    // ×0.1728
            arm_offset_f32(&y, SEG2_END_Y, &y, 1);   // +210
        }
        arm_clip_f32(&y, &pDst[i], OUT_MIN, OUT_MAX, 1);//最终限幅，保证输出 1~512 
    }
}

#if (ADC_POINT_NUM == 1024) //实测，使用1024点，在开启WiFi后底噪比较大，WiFi发包时噪声能达到60+
    #define SAMPLING_FREQ               (26000)  /* 采样频率26KHz */
    #define FREQ_RESOLUTION             (25.4f)  /* 频率分辨率 = 采样频率 / FFT大小 = 26000 / 1024 ≈ 25.4 Hz */
    #define MIN_FREQ_IDX                (12)     /* 起始频率    = MIN_FREQ_IDX*FREQ_RESOLUTION  = 12 *25.4=304.8Hz */
    #define LOW_FREQ_IDX                (32)     /* 低频截止频率 = LOW_FREQ_IDX*FREQ_RESOLUTION  = 32*25.4=812.8Hz */
    #define MID_FREQ_IDX                (115)    /* 中频截止频率 = MID_FREQ_IDX*FREQ_RESOLUTION  = 115*25.4=2921Hz */
    #define HIGH_FREQ_IDX               (300)    /* 高频截止频率 = HIGH_FREQ_IDX*FREQ_RESOLUTION = 300*25.4=7620Hz */
    #define MAX_FREQ_IDX                (400)    /* 结束频率    = MAX_FREQ_IDX*FREQ_RESOLUTION  = 400*25.4 =10160Hz */
#elif (ADC_POINT_NUM == 2048)
    #define SAMPLING_FREQ               (26000)  /* 采样频率26KHz */
    #define FREQ_RESOLUTION             (12.7f)  /* 频率分辨率 = 采样频率 / FFT大小 = 26000 / 2048 ≈ 12.7 Hz */
    #define MIN_FREQ_IDX                (5)      /* 起始频率    = MIN_FREQ_IDX*FREQ_RESOLUTION   = 6 *12.7=63Hz */
    #define LOW_FREQ_IDX                (64)     /* 低频截止频率 = LOW_FREQ_IDX*FREQ_RESOLUTION  = 64*12.7=812.8Hz */
    #define MID_FREQ_IDX                (220)    /* 中频截止频率 = MID_FREQ_IDX*FREQ_RESOLUTION  = 220*12.7=2794.0Hz */
    #define HIGH_FREQ_IDX               (600)    /* 高频截止频率 = HIGH_FREQ_IDX*FREQ_RESOLUTION = 600*12.7=7620.0Hz */
    #define MAX_FREQ_IDX                (700)    /* 结束频率    = MAX_FREQ_IDX*FREQ_RESOLUTION  = 700*12.7 =8890.0Hz */
#else
    #error "Please set correct ADC_POINT_NUM (1024 or 2048)"
#endif

static uint16_t min_freq_idx  = MIN_FREQ_IDX;
static uint16_t low_freq_idx  = LOW_FREQ_IDX;
static uint16_t mid_freq_idx  = MID_FREQ_IDX;
static uint16_t high_freq_idx = HIGH_FREQ_IDX;

int mic_fft_freq_set(uint16_t min_freq, uint16_t l_freq, uint16_t m_freq, uint16_t h_freq)
{
    if ((min_freq < MIN_FREQ_IDX || min_freq > MAX_FREQ_IDX) ||
        (l_freq   < MIN_FREQ_IDX || l_freq   > MAX_FREQ_IDX) ||
        (m_freq   < MIN_FREQ_IDX || m_freq   > MAX_FREQ_IDX) ||
        (h_freq   < MIN_FREQ_IDX || h_freq   > MAX_FREQ_IDX)) {
        LOG(LOG_LVL_INFO, "Frequency settings out of range! Ensure frequencies are between %dHz and %dHz.\r\n", 70, 8000);
        return -1;
    }
    if (!(l_freq < m_freq && m_freq < h_freq)) {
        LOG(LOG_LVL_INFO, "Frequency settings must satisfy: low < mid < high. Current settings: low %dHz, mid %dHz, high %dHz.\r\n", l_freq, m_freq, h_freq);
        return -1;
    }

    min_freq_idx  = l_freq / FREQ_RESOLUTION;
    low_freq_idx  = l_freq / FREQ_RESOLUTION;
    mid_freq_idx  = m_freq / FREQ_RESOLUTION;
    high_freq_idx = h_freq / FREQ_RESOLUTION;
    LOG(LOG_LVL_INFO, "MIC_FFT freqs set: low %dHz, mid %dHz, high %dHz\r\n", l_freq, m_freq, h_freq);
    return 0;
}

static void mic_fft_task_entry(void *params)
{   
    float **data_buff = NULL;
    arm_rfft_fast_init_2048_f32(&S);//arm_rfft_fast_init_f32(&S, FFT_SIZE);

    while(1)
    {
        drv_adc_mic_sample(data_buff);

        arm_rfft_fast_f32(&S, fft_buff, fft_buff, 0);
        arm_cmplx_mag_f32(fft_buff, fft_buff, FFT_MAG_LEN);           //arm_cmplx_mag_squared_f32(fft_buff, fft_buff, FFT_MAG_LEN);
        arm_scale_f32(fft_buff, 2.0f/FFT_SIZE, fft_buff, FFT_MAG_LEN);// 针对 arm_cmplx_mag_f32 结果归一化
        amp_compress_smooth_f32(fft_buff, fft_buff, FFT_MAG_LEN);     // 平滑压缩，提升弱信号的可见度，抑制强信号的过大幅值（单调递增）

        memset(g_fft_mag, 0, sizeof(g_fft_mag));
        for (uint16_t i = min_freq_idx; i < low_freq_idx; i++) {
            if((uint32_t)(fft_buff[i]) > g_fft_mag[0]) {
                g_fft_mag[0] = (uint32_t)(fft_buff[i]); // 低频幅值
            }
        }
        for (uint16_t i = low_freq_idx; i < mid_freq_idx; i++) {
            if((uint32_t)(fft_buff[i]) > g_fft_mag[1]) {
                g_fft_mag[1] = (uint32_t)(fft_buff[i]); // 中频幅值
            }
        }
        for (uint16_t i = mid_freq_idx; i < high_freq_idx; i++) {
            if((uint32_t)(fft_buff[i]) > g_fft_mag[2]) {
                g_fft_mag[2] = (uint32_t)(fft_buff[i]); // 高频幅值
            }
        }
        // for (uint16_t i = MIN_FREQ_IDX; i < MAX_FREQ_IDX; i++) {
        //     if((uint32_t)(fft_buff[i]) > g_fft_mag[3]) {
        //         g_fft_mag[3] = (uint32_t)(fft_buff[i]); // 全频幅值
        //     }
        //     LOG(LOG_LVL_INFO, "mag: %d\r\n", (uint32_t)(fft_buff[i]));
        // }
        // for (uint16_t i = 0; i < 100; i++) {
        //     LOG(LOG_LVL_INFO, "mag: 0\r\n");
        // }

        if (print_l_m_h_values) {
            LOG(LOG_LVL_INFO, "mic_fft: %d,%d,%d\r\n", g_fft_mag[0], g_fft_mag[1], g_fft_mag[2]);
        }
        
        if (fft_run_wait_time == OS_WAIT_FOREVER) {
            LOG(LOG_LVL_INFO, "MIC_FFT_Task will be blocked!\r\n");
        }
        OS_SemaphoreWait(&adc_fft_run_sem, fft_run_wait_time);
    }
}

void mic_fft_init(uint32_t task_priority, uint32_t task_stack_size)
{
    LOG(LOG_LVL_INFO, "MIC FFT lib:[Ver:%s] [build:%s-%s] [git:%s] %s\r\n", MIC_FFT_VER, __DATE__, __TIME__, LIB_GIT_INFO, LIB_COMPILER);

    drv_adc_mic_init();
    fft_buff = drv_adc_mic_buff_addr_get();

    OS_SemaphoreCreateBinary(&adc_fft_run_sem);
    OS_SemaphoreRelease(&adc_fft_run_sem);

    static OS_Thread_t adc_fft_thread;
    if(0 != OS_ThreadCreate(&adc_fft_thread, "MIC_FFT_Task", mic_fft_task_entry, NULL, (OS_Priority)task_priority, task_stack_size)) {
        LN_ASSERT(1);
    }
    LOG(LOG_LVL_INFO, "MIC_FFT_Task creat successful!\r\n");
}

void mic_fft_print_l_m_h_values_enable(bool enable) {
    print_l_m_h_values = enable;
}

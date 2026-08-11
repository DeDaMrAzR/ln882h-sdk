/**
 * @file colink_rf433_drv.c
 * @brief 433 遥控组件 - 驱动层（定时查询方式），LN882H/colink 适配版
 * @version 1.1
 *
 * 适配说明（相对原 Tuya 实现）：
 *  - 解码算法与全部时间阈值数学保持不变；
 *  - 50us 周期采样由 TIMER0 硬件定时器中断完成（仿 wifi_port.c 的 TIMER3 写法）；
 *  - GPIO 读取改用 hal_gpio_pin_input_read(port, pin)；
 *  - OS 抽象改用 OSAL（OS_Semaphore/OS_Thread/OS_Timer/OS_Malloc）。
 *
 * @copyright Copyright © HANGZHOU 2022 Tuya Inc. All rights reserved.
 *          LN882H platform adaptation (local-only).
 */
#include "colink_rf433_drv.h"

#include <string.h>
#include "osal/osal.h"
#include "hal/hal_gpio.h"
#include "hal/hal_timer.h"
#include "hal/hal_clock.h"
#include "ln882h.h"
#include "usr_ctrl.h"
#include "colink_define.h"

/***********************************************************
*************************micro define***********************
***********************************************************/
#define REMOTE_RECV_FLITER_TIME 300 // 遥控器接受过零时间，即在一定时间内接收到的遥控码一致需要过滤，ms

#define RF433_MIN_PERIOD_US        200      // 433最小的时基 us
#define HW_TIMER_FIQ_CLOSE_EXIT_US 250000UL // 退出关闭fiq的超时时间 us

#define REMOTE_STAND_RECV_LEN 24 * 2 // 遥控器地址码接收标准帧长度

#define HW_TIMER_PERIOD_US         50                          // 硬件定时器检测周期 us
#define HW_TIMER_MIN_DECREASE_HEAD (1500 / HW_TIMER_PERIOD_US) // 帧头min us
#define HW_TIMER_MAX_INCREASE_HEAD (1000 / HW_TIMER_PERIOD_US) // 帧头max us
#define HW_TIMER_MIN_DECREASE_S    (100 / HW_TIMER_PERIOD_US)  // 短时间 min
#define HW_TIMER_MAX_INCREASE_S    (500 / HW_TIMER_PERIOD_US)  // 短时间 maxm ， 增大遥控码兼容性
#define HW_TIMER_MIN_DECREASE_H    (200 / HW_TIMER_PERIOD_US)  // 长时间 min
#define HW_TIMER_MAX_INCREASE_H    (600 / HW_TIMER_PERIOD_US)  // 长时间 max

/* 433 解码使用的硬件定时器：TIMER0（TIMER3 被 WiFi 占用） */
#define RF433_HW_TIMER_BASE        TIMER0_BASE
#define RF433_HW_TIMER_IRQn        TIMER0_IRQn
/* 50us 中断优先级，取较高优先级保证采样节拍准确 */
#define RF433_HW_TIMER_PRIORITY    1

static OS_Thread_t remote_thrd_hdl;

/***********************************************************
*************************typedef define*********************
***********************************************************/
// 遥控器驱动结构体
typedef struct {
    REMOTE_DRV_S usr_cfg;  // 用户配置
    uint32_t     start_time_min; // 同步帧低电平时间
    uint32_t     start_time_max; // 同步帧低电平时间
    uint32_t     long_time_min;  // 数据bit的多时间min值
    uint32_t     long_time_max;  // 数据bit的多时间max值
    uint32_t     short_time_min; // 数据bit的多时间min值
    uint32_t     short_time_max; // 数据bit的多时间max值
    uint8_t      recv_addr[3];   // 当前接收的遥控地址
} remote_cfg_t;

/***********************************************************
*************************variable define********************
***********************************************************/
// 遥控器配置结构体指针
static remote_cfg_t *p_remote_cfg = NULL;
static remote_recv_handle sg_p_recv_cb = NULL; // 接受处理回调

static OS_Semaphore_t SemaphoreRecv; // 遥控器接受成功通知信号量

// 长按过滤
static uint32_t   sg_filter_time = REMOTE_RECV_FLITER_TIME; // 遥控过滤时间
static OS_Timer_t sg_fliter_tm;
static uint8_t    sg_is_fliter_ok = 1; // 长按过滤标志，默认300ms未接收到则ok

/***********************************************************
*************************function define********************
***********************************************************/

/************************************************* 特殊处理，只针对bk平台（空实现） ******************************************/
//开始rf接收时调用
static void tuya_rx_rf_interrupt_preprocess(void)
{
}

//退出rf接收时调用
static void tuya_rx_rf_interrupt_postprocess(void)
{
}

/************************************************* 硬件处理 **********************************************************/

static volatile uint32_t sg_recv_idx = 0;                          // 接受字节数
static uint32_t          sg_remote_arr[REMOTE_STAND_RECV_LEN + 1]; // 遥控器接收的地址码，共24字节

/**
 * @brief 硬件定时器(50us)采样回调，运行在 TIMER0 中断上下文
 *
 * @param[in] param 未使用
 */
static void __hw_timer_detect_cb(void *param)
{
    (void)param;
    static uint8_t  bStatuChange = 0;
    static uint8_t  bLastLevel = 0;
    static uint32_t fiqCnt;       // fiq时间计数
    static uint8_t  is_fiq_close; // fiq是否已关闭

    // 如果fiq关闭后，一直没接收到有效遥控码，则等待超时后关闭
    if (is_fiq_close && ++fiqCnt > (HW_TIMER_FIQ_CLOSE_EXIT_US / HW_TIMER_PERIOD_US)) {
        is_fiq_close = 0;
        fiqCnt = 0;
        tuya_rx_rf_interrupt_postprocess();
    }

    sg_remote_arr[sg_recv_idx]++; // 计数加一

    uint8_t bGpioLevel = hal_gpio_pin_input_read(p_remote_cfg->usr_cfg.gpio_port, p_remote_cfg->usr_cfg.gpio_pin);
    if (bGpioLevel != bLastLevel) {
        bStatuChange = 1;
    }

    if (bStatuChange == 0) {
        return;
    }
    // IO发生改变
    bStatuChange = 0;
    bLastLevel = bGpioLevel;

    if (sg_recv_idx == 0) {
        // 帧头检测：需要读到高电平，且低电平时间满足需求
        if (bGpioLevel == 1 &&
            sg_remote_arr[sg_recv_idx] > p_remote_cfg->start_time_min && sg_remote_arr[sg_recv_idx] < p_remote_cfg->start_time_max) {
            fiqCnt = 0;
            sg_recv_idx = 1;
            is_fiq_close = 1;
            tuya_rx_rf_interrupt_preprocess();
        } else {
            sg_remote_arr[sg_recv_idx] = 0;
        }
    } else {
        // 数据: 判断低电平时间范围，高电平时间范围
        if ((sg_remote_arr[sg_recv_idx] > p_remote_cfg->short_time_min && sg_remote_arr[sg_recv_idx] < p_remote_cfg->short_time_max) ||
            (sg_remote_arr[sg_recv_idx] > p_remote_cfg->long_time_min && sg_remote_arr[sg_recv_idx] < p_remote_cfg->long_time_max)) {
            if (++sg_recv_idx >= REMOTE_STAND_RECV_LEN + 1) {
                // 一帧接收完成
                fiqCnt = 0;
                sg_recv_idx = 0;
                is_fiq_close = 0;
                tuya_rx_rf_interrupt_postprocess();

                // 接受成功，post 二值信号量（OS_SemaphoreRelease 在 ISR 上下文走 xSemaphoreGiveFromISR）
                OS_SemaphoreRelease(&SemaphoreRecv);
            }
        } else {
            sg_recv_idx = 0;
            memset(sg_remote_arr, 0, sizeof(sg_remote_arr));

            // 再次帧头检测，这次不用关闭fiq
            if (bGpioLevel == 1 &&
                sg_remote_arr[sg_recv_idx] > p_remote_cfg->start_time_min && sg_remote_arr[sg_recv_idx] < p_remote_cfg->start_time_max) {
                sg_recv_idx = 1;
                fiqCnt = 0;
            }
        }
    }
}

/**
 * @brief TIMER0 中断服务函数：每 50us 触发一次 __hw_timer_detect_cb
 */
void TIMER0_IRQHandler(void);  /* prototype（满足 -Wmissing-prototypes） */
void TIMER0_IRQHandler(void)
{
    if (hal_tim_get_it_flag(RF433_HW_TIMER_BASE, TIM_IT_FLAG_ACTIVE) == 1) {
        __hw_timer_detect_cb(NULL);
        hal_tim_clr_it_flag(RF433_HW_TIMER_BASE, TIM_IT_FLAG_ACTIVE);
    }
}

/*********************************************** basic func ************************************************************/

/**
 * @brief 将8个1字节的byte[0,1]转换为一个hex字节
 *        采用小端，即首bit为最高位bit
 * @param bit_data 1字节的byte[0,1]，构成每一个地址码的bit
 * @return uint8_t 16进制的地址码
 */
static inline uint8_t __convert_bit_data_to_hex_data(uint8_t *bit_data)
{
    uint8_t val = 0;
    uint8_t i;
    uint8_t temp;

    for (i = 8; i > 0; i--) {
        temp = (bit_data[8 - i] > 0) ? 1 : 0;
        val |= ((1 << (i - 1)) * temp);
    }

    return val;
}

/**
 * @brief 用于清空长按过滤标志位
 *
 * @param[in] arg 定时器参数
 */
static void __recv_continue_fliter_timer_cb(void *arg)
{
    (void)arg;
    Log_d("433 continue check filter ok!");
    sg_is_fliter_ok = 1;
}

/**
 * @brief 更新接收到的遥控码地址
 */
static void __update_recv_remote_addr(void)
{
    uint8_t arr_remote[24] = {0};
    uint8_t index = 0;
    int i = 1;
    for (; i < REMOTE_STAND_RECV_LEN + 1;) {
        if (sg_remote_arr[i] < sg_remote_arr[i + 1]) {
            arr_remote[index] = 0;
        } else {
            arr_remote[index] = 1;
        }
        i += 2;
        index++;
    }
    p_remote_cfg->recv_addr[0] = __convert_bit_data_to_hex_data(&arr_remote[0]);
    p_remote_cfg->recv_addr[1] = __convert_bit_data_to_hex_data(&arr_remote[8]);
    p_remote_cfg->recv_addr[2] = __convert_bit_data_to_hex_data(&arr_remote[16]);
}

/**
 * @brief 判断能否被控制，遥控码需要经过时间过滤
 *        当遥控长按时，会一直接收到遥控码，如果300ms内一直接收为同一遥控码，则被过滤，返回false
 * @return 0 - 不能控制，被过滤； 1 - 能控制
 */
static uint8_t __is_ctrl_by_continue_recv(void)
{
    uint8_t is_ctrl = 0;
    if (1 == sg_is_fliter_ok) {
        sg_is_fliter_ok = 0;
        is_ctrl = 1;
    }

    // 每次接收到遥控码都(重新)启动过滤定时器：
    //  - 首帧时定时器尚未启动，OS_TimerChangePeriod 会将其启动；
    //  - 持续接收(长按)期间不断重置周期，使 sg_is_fliter_ok 保持为0；
    //  - 停止接收超过 sg_filter_time(默认300ms) 后定时器到期，
    //    __recv_continue_fliter_timer_cb 会把 sg_is_fliter_ok 重新置1，
    //    从而允许下一次遥控码再次触发回调。
    OS_TimerChangePeriod(&sg_fliter_tm, sg_filter_time);
    return is_ctrl;
}

/**
 * @brief 处理遥控器任务
 *
 * @param[in] pArg 此处无用
 */
static void __remote_task(void *pArg)
{
    (void)pArg;
    // 初始化默认会post一个信号量出来，需要先处理一次
    OS_SemaphoreWait(&SemaphoreRecv, OS_WAIT_FOREVER);
    Log_d("remote task init success");

    while (1) {
        OS_SemaphoreWait(&SemaphoreRecv, OS_WAIT_FOREVER);
        __update_recv_remote_addr();

        uint32_t remote_addr = ((uint32_t)p_remote_cfg->recv_addr[0]) | ((uint32_t)p_remote_cfg->recv_addr[1] << 8) | ((uint32_t)p_remote_cfg->recv_addr[2] << 16);
        if (remote_addr == 0xffffff) {
            continue;
        }

        if (__is_ctrl_by_continue_recv() && sg_p_recv_cb) {
            sg_p_recv_cb(remote_addr);
        }
    }
}
/********************************************** interface *************************************************************/

/**
 * @brief rf433遥控器驱动初始化
 *
 * @param[in] p_remote 遥控器配置结构体指针
 * @param[in] func     接收成功回调
 * @return 0 成功，非 0 失败
 */
int colink_remote_driver_init(REMOTE_DRV_S *p_remote, remote_recv_handle func)
{
    static uint8_t is_433_init = 0;

    if (p_remote == NULL) {
        Log_e("rf433 not enable");
        return -1;
    }

    if (is_433_init) {
        Log_w("rf433 init already");
        return 0;
    }

    // 申请内存
    remote_cfg_t *p_cfg = (remote_cfg_t *)OS_Malloc(sizeof(remote_cfg_t));
    if (NULL == p_cfg) {
        Log_e("rf433 malloc fail");
        return -2;
    }
    memset(p_cfg, 0, sizeof(remote_cfg_t));
    p_remote_cfg = p_cfg;
    // 拷贝应用层的配置
    memmove(&p_remote_cfg->usr_cfg, p_remote, sizeof(REMOTE_DRV_S));

    if (p_remote_cfg->usr_cfg.freq_min >= RF433_MIN_PERIOD_US) {
        /* 整数运算，等价于原 float 表达式的向下取整（避免 -Wfloat-conversion/-Wdouble-promotion） */
        uint32_t freq_us = p_remote_cfg->usr_cfg.freq_min;
        p_remote_cfg->start_time_min = freq_us * 31 / HW_TIMER_PERIOD_US - HW_TIMER_MIN_DECREASE_HEAD; // 帧头最小时间 us
        p_remote_cfg->start_time_max = freq_us * 31 / HW_TIMER_PERIOD_US + HW_TIMER_MAX_INCREASE_HEAD;
        p_remote_cfg->short_time_min = freq_us * 9  / (10 * HW_TIMER_PERIOD_US) - HW_TIMER_MIN_DECREASE_S; // 只允许差一个检测单位
        p_remote_cfg->short_time_max = freq_us * 11 / (10 * HW_TIMER_PERIOD_US) + HW_TIMER_MAX_INCREASE_S;
        p_remote_cfg->long_time_min  = freq_us * 27 / (10 * HW_TIMER_PERIOD_US) - HW_TIMER_MIN_DECREASE_H;
        p_remote_cfg->long_time_max  = freq_us * 33 / (10 * HW_TIMER_PERIOD_US) + HW_TIMER_MAX_INCREASE_H;
    } else {
        Log_e("input 433 time too small:%d", p_remote_cfg->usr_cfg.freq_min);
        OS_Free(p_cfg);
        p_remote_cfg = NULL;
        return -3;
    }
    Log_i("[433]-start_us:[%d:%d], short:[%d:%d], long:[%d:%d]",
          p_remote_cfg->start_time_min, p_remote_cfg->start_time_max,
          p_remote_cfg->short_time_min, p_remote_cfg->short_time_max,
          p_remote_cfg->long_time_min, p_remote_cfg->long_time_max);

    if (func) {
        sg_p_recv_cb = func;
    }

    // 二值信号量创建（计数 0/1）
    if (OS_OK != OS_SemaphoreCreate(&SemaphoreRecv, 0, 1)) {
        Log_e("rf433 semaphore create fail");
        OS_Free(p_cfg);
        p_remote_cfg = NULL;
        return -4;
    }

    // 接收处理线程
    if (OS_OK != OS_ThreadCreate(&remote_thrd_hdl, "rf433_task", __remote_task, NULL,
                                 OS_PRIORITY_BELOW_NORMAL, 4 * 1024)) {
        Log_e("rf433 thread create fail");
        OS_Free(p_cfg);
        p_remote_cfg = NULL;
        return -5;
    }

    // 软件定时器（长按过滤）
    if (OS_OK != OS_TimerCreate(&sg_fliter_tm, OS_TIMER_ONCE, __recv_continue_fliter_timer_cb, NULL, sg_filter_time)) {
        Log_e("rf433 sw timer create fail");
        OS_Free(p_cfg);
        p_remote_cfg = NULL;
        return -6;
    }

    // GPIO 配置：上拉输入
    gpio_init_t_def gpio_cfg = {0};
    gpio_cfg.pin   = p_remote_cfg->usr_cfg.gpio_pin;
    gpio_cfg.pull  = GPIO_PULL_UP;
    gpio_cfg.speed = GPIO_HIGH_SPEED;
    gpio_cfg.mode  = GPIO_MODE_DIGITAL;
    gpio_cfg.dir   = GPIO_INPUT;
    hal_gpio_init(p_remote_cfg->usr_cfg.gpio_port, &gpio_cfg);
    Log_i("*** driver remote io: port=0x%x pin=0x%x ***", p_remote_cfg->usr_cfg.gpio_port, p_remote_cfg->usr_cfg.gpio_pin);

    // 硬件定时器配置：50us 周期（仿 wifi_port.c 的 wlib_hwtimer_init，改用 TIMER0）
    tim_init_t_def tim_cfg = {0};
    tim_cfg.tim_load_value = ((hal_clock_get_apb0_clk() / 1000000) / 40) * HW_TIMER_PERIOD_US - 1;
    tim_cfg.tim_mode       = TIM_USER_DEF_CNT_MODE;
    tim_cfg.tim_div        = 39;

    NVIC_SetPriority(RF433_HW_TIMER_IRQn, RF433_HW_TIMER_PRIORITY);
    NVIC_EnableIRQ(RF433_HW_TIMER_IRQn);
    hal_tim_it_cfg(RF433_HW_TIMER_BASE, TIM_IT_FLAG_ACTIVE, HAL_ENABLE);
    hal_tim_init(RF433_HW_TIMER_BASE, &tim_cfg);
    hal_tim_en(RF433_HW_TIMER_BASE, HAL_ENABLE);

    is_433_init = 1;

    Log_i("colink driver remote init success");
    return 0;
}

/**
 * @brief 设置过滤时间，即接收的遥控码不变，则不触发回调，需要这段时间不接收
 *        或者接收到其他遥控码才能再次执行回调
 * @param[in] filter_time 过滤时间 ms，0代表接收到即触发回调；默认为300ms
 */
void colink_remote_driver_set_filter_time(uint32_t filter_time)
{
    sg_filter_time = filter_time;
}

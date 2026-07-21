
#define MRS_SUPPORT_BL0937

#ifdef MRS_SUPPORT_BL0937

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <FreeRTOS.h>
#include <task.h>
#include <math.h>
#include <sys/time.h>

#include <ln_drv_gpio.h>
#include "utils/debug/log.h"

#include "ln_drv_bl0937.h"
//#include "meross_utils.h"
#include "hal/hal_adv_timer.h"
#include "usr_ctrl.h"
#include "osal/osal.h"

#define BL_VOLTAGE_RATIO    (127254400)
#define BL_CURRENT_RATIO    (11642025)
#define BL_POWER_RATIO      (1394088000)
#define BL_ENERGY_RATIO     (2600)

static uint64_t _bl_voltage_ratio   = BL_VOLTAGE_RATIO;
static uint64_t _bl_current_ratio   = BL_CURRENT_RATIO;
static uint64_t _bl_power_ratio     = BL_POWER_RATIO;
static uint64_t _bl_engery_ratio    = BL_ENERGY_RATIO;


uint8_t _cf_pin;
uint8_t _cf1_pin;
uint8_t _sel_pin;

static volatile uint64_t _voltage_pulse_width = 0; //Unit: us
static volatile uint64_t _current_pulse_width = 0; //Unit: us
static volatile uint64_t _power_pulse_width   = 0; //Unit: us
static volatile uint64_t _pulse_count = 0;

uint32_t _current = 0;
uint32_t _voltage = 0;
uint32_t _power   = 0;

volatile uint8_t _mode;

volatile uint64_t _last_cf_interrupt = 0;
volatile uint64_t _last_cf1_interrupt = 0;
volatile uint64_t _first_cf1_interrupt = 0;

static uint64_t cur_time_us = 0;
void ADV_TIMER_IRQHandler()
{
    GLOBAL_INT_DISABLE();
    cur_time_us += hal_adv_tim_get_count(ADV_TIMER_5_BASE);
    hal_adv_tim_a_en(ADV_TIMER_5_BASE,HAL_DISABLE);
    hal_adv_tim_clr_it_flag(ADV_TIMER_5_BASE,ADV_TIMER_IT_FLAG_CMPA);
    hal_adv_tim_a_en(ADV_TIMER_5_BASE,HAL_ENABLE);
    GLOBAL_INT_RESTORE();
}

void bl0937_timestamp_us_init(void)
{
    adv_tim_init_t_def adv_tim_init;
    memset(&adv_tim_init,0,sizeof(adv_tim_init));
    adv_tim_init.adv_tim_clk_div = 39;
    adv_tim_init.adv_tim_load_value =  65535;
    adv_tim_init.adv_tim_cmp_a_value = 50000 - 2;
    adv_tim_init.adv_tim_cmp_b_value = 50000 - 2;
    adv_tim_init.adv_tim_dead_gap_value = 0;
    adv_tim_init.adv_tim_dead_en = ADV_TIMER_DEAD_DIS;
    adv_tim_init.adv_tim_cnt_mode = ADV_TIMER_CNT_MODE_INC;
    adv_tim_init.adv_tim_cha_en = ADV_TIMER_CHA_EN;
    adv_tim_init.adv_tim_cha_it_mode = ADV_TIMER_CHA_IT_MODE_INC;
    hal_adv_tim_init(ADV_TIMER_5_BASE,&adv_tim_init);
    hal_adv_tim_it_cfg(ADV_TIMER_5_BASE,ADV_TIMER_IT_FLAG_CMPA,HAL_ENABLE);
    NVIC_SetPriority(ADV_TIMER_IRQn,     1);
    NVIC_EnableIRQ(ADV_TIMER_IRQn);
}


uint64_t bl0937_read_timestamp_us(void)
{
    return cur_time_us + hal_adv_tim_get_count(ADV_TIMER_5_BASE);
}

static void bl0937_checkCFSignal(void)
{
    const uint64_t now = bl0937_read_timestamp_us();

    if ((now - _last_cf_interrupt) > PULSE_TIMEOUT)
        _power_pulse_width = 0;
}

static void  bl0937_cf_interrupt_handler(int id, int event)
{
    const uint64_t now = bl0937_read_timestamp_us();
    _power_pulse_width = now - _last_cf_interrupt;
    _last_cf_interrupt = now;
    _pulse_count++;
}

static void bl0937_cf1_interrupt_handler(int id, int event)
{
    const uint64_t now = bl0937_read_timestamp_us();

    if ((now - _first_cf1_interrupt) > PULSE_TIMEOUT) {

        uint64_t pulse_width;

        if (_last_cf1_interrupt == _first_cf1_interrupt) {
            pulse_width = 0;
        } else {
            pulse_width = now - _last_cf1_interrupt;
        }

        if (_mode == MODE_CURRENT) {
            _current_pulse_width = pulse_width;
        } else {
            _voltage_pulse_width = pulse_width;
        }

        _mode = 1 - _mode;

        mrs_gpio_set(_sel_pin, _mode);

        _first_cf1_interrupt = now;
    }

    _last_cf1_interrupt = now;
}
void bl0937_init(uint8_t cf_pin, uint8_t cf1_pin, uint8_t sel_pin, uint8_t mode)
{
    mrs_gpio_config_t config;
    config.direction = MRS_GPIO_MODE_INPUT;
    config.intr_type = MRS_GPIO_IRQ_FALL;
    config.pull_mode = MRS_GPIO_PULL_UP;
    
    mrs_gpio_init(cf_pin,  config);
    mrs_gpio_init(cf1_pin, config);
    
    config.direction = MRS_GPIO_MODE_OUTPUT;
    config.intr_type = MRS_GPIO_IRQ_NONE;
    mrs_gpio_init(sel_pin,  config);
    mrs_gpio_set(sel_pin, mode); //0=MODE_CURRENT, 1=MODE_VOLTAGE
    
    mrs_gpio_irq_init(cf_pin, MRS_GPIO_IRQ_FALL,  bl0937_cf_interrupt_handler);
    mrs_gpio_irq_init(cf1_pin, MRS_GPIO_IRQ_FALL, bl0937_cf1_interrupt_handler);
    
    mrs_gpio_irq_enable(cf_pin);
    mrs_gpio_irq_enable(cf1_pin);
    
    _sel_pin = sel_pin;
    _cf_pin = cf_pin;
    _cf1_pin = cf1_pin;
}

int bl0937_getCurrent(void)
{
    // Power measurements are more sensitive to switch offs,
    // so we first check if power is 0 to set _current to 0 too
    bl0937_getActivePower();

    if (_power == 0) {
        _current_pulse_width = 0;
    }

    _current = (_current_pulse_width > 0) ? (_bl_current_ratio / _current_pulse_width)  : 0;
    //_current = 385;//TODO:test code//mA
    Log_i("c: %d ma, _c_width: %llu", _current, _current_pulse_width);
    return _current;
}

int bl0937_getVoltage(void)
{
    _voltage = (_voltage_pulse_width > 0) ? (_bl_voltage_ratio / _voltage_pulse_width) : 0;
    //_voltage = 221160;//TODO:test code//220V unit:0.1V
    Log_i("v: %d mv, _v_width: %llu", _voltage, _voltage_pulse_width);
    return _voltage;
}

uint64_t bl0937_getEnergy(void)
{
    //_pulse_count += 354000; //TODO:test code
    Log_i("e: %llu w/h, _p_width: %llu", _pulse_count / _bl_engery_ratio, _pulse_count);
    return _pulse_count > 0 ? _pulse_count / _bl_engery_ratio : 0;
}

static void bubble_sort(uint32_t arr[], uint32_t n)
{
    for (int i = 0; i < n - 1; i++)
    {
        for (int j = 0; j < n - i - 1; j++)
        {
            if (arr[j] > arr[j + 1]) {
                // swap arr[j] , arr[j+1]
                uint32_t temp = arr[j];
                arr[j] = arr[j + 1];
                arr[j + 1] = temp;
            }
        }
    }
}

int bl0937_getActivePower(void)
{
    static uint32_t p_in[5]  = {0};
    static uint32_t p_out[5] = {0};

    bl0937_checkCFSignal();
    _power = (_power_pulse_width > 0) ? (_bl_power_ratio / _power_pulse_width) : 0;

    p_in[0] = p_in[1];
    p_in[1] = p_in[2];
    p_in[2] = p_in[3];
    p_in[3] = p_in[4];
    p_in[4] = _power;
    memcpy(p_out, p_in, sizeof(p_out));
    bubble_sort(p_out, sizeof(p_out) / sizeof(uint32_t));
    _power = p_out[2];

    //_power = 91000;

    Log_i("p: %d mw, _p_width: %llu", _power, _power_pulse_width);
    return _power;
}

void bl0937_resetEnergy(unsigned int energy)
{
    _pulse_count = energy > 0 ? energy * _bl_engery_ratio : 0;
}

void bl0937_ratio_set(bl0937_ratio_t ratio)
{
    _bl_voltage_ratio   = ratio._v_ratio;
    _bl_current_ratio   = ratio._c_ratio;
    _bl_power_ratio     = ratio._p_ratio;
    _bl_engery_ratio    = ratio._e_ratio;
    Log_i("v:%llu,c:%llu,p:%llu,e:%llu", _bl_voltage_ratio, _bl_current_ratio, _bl_power_ratio, _bl_engery_ratio);
}

void bl0937_ratio_get(bl0937_ratio_t *ratio)
{
    ratio->_v_ratio = _bl_voltage_ratio;
    ratio->_c_ratio = _bl_current_ratio;
    ratio->_p_ratio = _bl_power_ratio;
    ratio->_e_ratio = _bl_engery_ratio;
}

//电量校准过程中，稳压源参数： 220V±3V 392mA±15mA 87W±2W
int bl0937_ratio_check(void)
{
    if(!_pulse_count || !_current_pulse_width || !_voltage_pulse_width || !_power_pulse_width)
        return -1;
    Log_i("old v:%llu,c:%llu,p:%llu,e:%llu", _bl_voltage_ratio, _bl_current_ratio, _bl_power_ratio, _bl_engery_ratio);

    // 计算 0.0001 度需要的时间
    uint32_t power_sample_ms = 1000 * 3600 / 864;
    uint64_t power_sample_us = bl0937_read_timestamp_us();
    _pulse_count = 0;

    uint64_t p_out[5] = {0};

    for(int i=0;i<5;i++) {
        p_out[i] = _power_pulse_width;
        OS_MsDelay(200);
    }

    bubble_sort(p_out, 5);
    //Log_i("count v:%llu,c:%llu,p:%llu", _voltage_pulse_width, _current_pulse_width, p_out[2]);

    _bl_voltage_ratio = 220*1000*_voltage_pulse_width;
    _bl_current_ratio = 395*_current_pulse_width;
    _bl_power_ratio   = 864*100*p_out[2];//86.4w*1000

    while ((bl0937_read_timestamp_us()-power_sample_us) < power_sample_ms*1000) {
        // nothing to do;
        OS_MsDelay(1);
    }
    if(_pulse_count > 1)
        _bl_engery_ratio = (_pulse_count -1) * 10;

    Log_i("new v:%llu,c:%llu,p:%llu,e:%llu", _bl_voltage_ratio, _bl_current_ratio, _bl_power_ratio, _bl_engery_ratio);

    return 0;
}

#endif

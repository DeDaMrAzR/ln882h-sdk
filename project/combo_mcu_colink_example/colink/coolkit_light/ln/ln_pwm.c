#include "ln_pwm.h"
#include "utils/debug/log.h"
#include "ln_drv_pwm.h"

struct pwm_hw_cfg_t g_pwm_hw_cfg = {0};

void lnPwmDutySet(float duty_out1, float duty_out2, float duty_out3, float duty_out4, float duty_out5)
{
    // LOG(LOG_LVL_INFO, "out1 : %f, out2: %f, out3: %f, out4: %f, out5: %f\r\n", duty_out1, duty_out2, duty_out3, duty_out4, duty_out5);
    pwm_set_duty(PWM_CHA_0, duty_out1);
    pwm_set_duty(PWM_CHA_1, duty_out2);
    pwm_set_duty(PWM_CHA_2, duty_out3);
    pwm_set_duty(PWM_CHA_3, duty_out4);
    pwm_set_duty(PWM_CHA_4, duty_out5);
}

void lnPwmInit(void)
{
    // 初始化PWM,设置频率为10K,占空比为0%
    if(g_pwm_hw_cfg.ext_cfg_en)
    {
        for(int i=0;i<5;i++)
        {
            gpio_port_t port = g_pwm_hw_cfg.pin[i] > 15 ? GPIO_B : GPIO_A;
            gpio_pin_t  pin  = GPIO_PIN_0 << (g_pwm_hw_cfg.pin[i] % 15);
            pwm_init(g_pwm_hw_cfg.freq[i], 0, PWM_CHA_0+i, port, pin);
        }
    }
    else
    {
        pwm_init(8000, 0, PWM_CHA_0, GPIO_A, GPIO_PIN_1);
        pwm_init(8000, 0, PWM_CHA_1, GPIO_A, GPIO_PIN_4);
        pwm_init(8000, 0, PWM_CHA_2, GPIO_A, GPIO_PIN_5);
        pwm_init(8000, 0, PWM_CHA_3, GPIO_A, GPIO_PIN_6);
        pwm_init(8000, 0, PWM_CHA_4, GPIO_A, GPIO_PIN_7);
    }
    pwm_start(PWM_CHA_0);
    pwm_start(PWM_CHA_1);
    pwm_start(PWM_CHA_2);
    pwm_start(PWM_CHA_3);
    pwm_start(PWM_CHA_4);
}

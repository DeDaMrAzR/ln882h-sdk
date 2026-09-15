#include "ln_pwm.h"
#include "utils/debug/log.h"
#include "ln_drv_pwm.h"
#include "colink_user_config.h"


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
    colink_usr_config *usr_cfg = get_colink_usr_cfg();

    // 初始化PWM,设置频率为10K,占空比为0%
    for(int i=0;i<DEVICE_CHANNEL_NUM_MAX;i++)
    {
        gpio_port_t port = (GPIOA_BASE == usr_cfg->pwm_cfg[i].pio.port) ? GPIO_A : GPIO_B;
        pwm_init(usr_cfg->pwm_cfg[i].freq, 0, PWM_CHA_0+i, port, usr_cfg->pwm_cfg[i].pio.pin);
    }

    pwm_start(PWM_CHA_0);
    pwm_start(PWM_CHA_1);
    pwm_start(PWM_CHA_2);
    pwm_start(PWM_CHA_3);
    pwm_start(PWM_CHA_4);
}

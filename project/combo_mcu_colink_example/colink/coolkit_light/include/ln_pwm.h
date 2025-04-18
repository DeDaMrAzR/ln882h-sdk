#ifndef __LN_PWM_H__
#define __LN_PWM_H__

struct pwm_hw_cfg_t {
    int ext_cfg_en;
    int freq[5];
    int pin[5];
};

extern struct pwm_hw_cfg_t g_pwm_hw_cfg;

void lnPwmDutySet(float duty_out1, float duty_out2, float duty_out3, float duty_out4, float duty_out5);

void lnPwmInit(void);

#endif /**< __LN_PWM_H__ */

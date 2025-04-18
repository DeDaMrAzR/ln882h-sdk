/*
 * Copyright (c) 2020 Bouffalolab.
 *
 * This file is part of
 *     *** Bouffalolab Software Dev Kit ***
 *      (see www.bouffalolab.com).
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *   1. Redistributions of source code must retain the above copyright notice,
 *      this list of conditions and the following disclaimer.
 *   2. Redistributions in binary form must reproduce the above copyright notice,
 *      this list of conditions and the following disclaimer in the documentation
 *      and/or other materials provided with the distribution.
 *   3. Neither the name of Bouffalo Lab nor the names of its contributors
 *      may be used to endorse or promote products derived from this software
 *      without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#include "i2c_gpio.h"
#include "FreeRTOS.h"
#include "task.h"

#define PLATFORM_DISABLE_IRQ()                                  taskENTER_CRITICAL()
#define PLATFORM_ENABLE_IRQ()                                   taskEXIT_CRITICAL()

#define IIC_PIN_OUTPUT_X(gpio_base, pin, level)                 do{ if (level) hal_gpio_pin_set(gpio_base, (gpio_pin_t)pin);else hal_gpio_pin_reset(gpio_base, (gpio_pin_t)pin);}while (0);
#define IIC_PIN_INPUT(gpio_base, pin)                           (hal_gpio_pin_read(gpio_base, (gpio_pin_t)pin))

static uint16_t g_iic_scl = DEVICE_INIT_IIC_GPIO_SCL;
static uint16_t g_iic_sda = DEVICE_INIT_IIC_GPIO_SDA;
static uint32_t g_iic_scl_port = DEVICE_INIT_IIC_PORT_SCL;
static uint32_t g_iic_sda_port = DEVICE_INIT_IIC_PORT_SDA;

struct iic_hw_cfg_t g_iic_hw_cfg = {0};

static void gpioOutputMode(uint32_t port, uint16_t pin)
{
    gpio_init_t_def gpio_init;
    memset(&gpio_init,0,sizeof(gpio_init));        //清零结构体

    gpio_init.dir   = GPIO_OUTPUT;                 //配置GPIO方向，输入或者输出
    gpio_init.pin   = (gpio_pin_t)pin;               //配置GPIO引脚号
    gpio_init.speed = GPIO_HIGH_SPEED;             //设置GPIO速度
    gpio_init.mode  = GPIO_MODE_DIGITAL;           //设置引脚为数字引脚
    gpio_init.pull  = GPIO_PULL_UP;                //设置引脚为上拉
    hal_gpio_init(port, &gpio_init);          //初始化GPIO
}

static void gpioInputMode(uint32_t port, uint16_t pin)
{
    gpio_init_t_def gpio_init;
    gpio_init.dir   = GPIO_INPUT;                  //配置GPIO方向，输入或者输出
    gpio_init.pin   = (gpio_pin_t)pin;                  //配置GPIO引脚号
    gpio_init.speed = GPIO_HIGH_SPEED;             //设置GPIO速度
    gpio_init.mode  = GPIO_MODE_DIGITAL;           //设置引脚为数字引脚
    gpio_init.pull  = GPIO_PULL_UP;                //设置引脚为上拉
    hal_gpio_init(port,&gpio_init);          //初始化GPIO
}

static void delayUs(int us)
{
    volatile int cnt = 6 * us;
    while(cnt--);
}

void __delay_us (uint16_t us)
{
    delayUs(us);
}
 
//产生IIC起始信号
void i2c_start(void)
{
    gpioOutputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 1);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
    __delay_us(4);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 0);
    __delay_us(4);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
}

//产生IIC停止信号
void i2c_stop(void)
{
    gpioOutputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 0);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
    __delay_us(4);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
    __delay_us(4);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 1);
    __delay_us(4);
}

//等待应答信号到来
uint8_t i2c_ack_wait(void)
{
    uint16_t ucErrTime=0;

    gpioInputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 1);
    __delay_us(4);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
    __delay_us(4);
    while(IIC_PIN_INPUT(g_iic_sda_port, g_iic_sda)) {
        ucErrTime++;
        if(ucErrTime>800) {
            i2c_stop();
            return 1;
        }
    }
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
    return 0;
}
//产生ACK应答
void i2c_ack(void)
{
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
    gpioOutputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 0);
    __delay_us(2);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
    __delay_us(4);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
}
//不产生ACK应答
void i2c_nack(void)
{
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
    gpioOutputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 1);
    __delay_us(2);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
    __delay_us(2);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
}

//IIC发送一个字节
void i2c_byte_send(uint8_t txd)
{
    uint8_t t;

    PLATFORM_DISABLE_IRQ();
    gpioOutputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
    for(t=0;t<8;t++)
    {
        if ((txd&0x80)>>7) {
            IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 1);
        } else {
            IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 0);
        }
        txd<<=1;
        __delay_us(4);   //对TEA5767这三个延时都是必须的
        IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
        __delay_us(6);
        IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
        __delay_us(4);
    }
    PLATFORM_ENABLE_IRQ();
}

//读1个字节，ack=1时，发送ACK，ack=0，发送nACK
uint8_t i2c_byte_read(uint8_t ack)
{
    unsigned char i,receive=0;

    PLATFORM_DISABLE_IRQ();
    gpioInputMode(g_iic_sda_port, g_iic_sda);

    for(i=0;i<8;i++ ) {
        IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 0);
        __delay_us(4);
        IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
        receive<<=1;
        if(IIC_PIN_INPUT(g_iic_sda_port, g_iic_sda)) {
            receive++;
        }
        __delay_us(6);
    }

    if (!ack) {
        i2c_nack();//发送nACK
    } else {
        i2c_ack(); //发送ACK
    }
    PLATFORM_ENABLE_IRQ();
    
    return receive;
}

void i2c_init(void)
{
    if(g_iic_hw_cfg.ext_cfg_en)
    {
        if(g_iic_hw_cfg.pin_scl > 15)
            g_iic_scl_port = GPIOB_BASE;
        else
            g_iic_scl_port = GPIOA_BASE;
        if(g_iic_hw_cfg.pin_sda > 15)
            g_iic_sda_port = GPIOB_BASE;
        else
            g_iic_sda_port = GPIOA_BASE;

        g_iic_scl = GPIO_PIN_0 << (g_iic_hw_cfg.pin_scl % 15);
        g_iic_sda = GPIO_PIN_0 << (g_iic_hw_cfg.pin_sda % 15);
    }

    gpioOutputMode(g_iic_scl_port, g_iic_scl);
    gpioOutputMode(g_iic_sda_port, g_iic_sda);
    IIC_PIN_OUTPUT_X(g_iic_sda_port, g_iic_sda, 1);
    IIC_PIN_OUTPUT_X(g_iic_scl_port, g_iic_scl, 1);
}

#include "hal/hal_gpio.h"

#include "ln_types.h"
#include "ln_drv_gpio.h"


struct gpio_port_obj {
    int          port;
    int          inited;
    void        *irq_handler;
    int          even;
};

#define GET_GPIO_PORT_BY_PORT(port) (port<13?GPIOA_BASE:GPIOB_BASE) 
#define GET_GPIO_PIN_BY_PORT(port)  (port<13?(1 << (port%13)):(1 << (port-10))) 

typedef void (*gpio_cb_fun)(int id, int event);


static struct gpio_port_obj GPIO_PORT[] = {
    {.port = 0,  .inited = 0},//A0
    {.port = 1,  .inited = 0},
    {.port = 2,  .inited = 0},
    {.port = 3,  .inited = 0},
    {.port = 4,  .inited = 0},
    {.port = 5,  .inited = 0},
    {.port = 6,  .inited = 0},
    {.port = 7,  .inited = 0},
    {.port = 8,  .inited = 0},
    {.port = 9,  .inited = 0},
    {.port = 10, .inited = 0},
    {.port = 11, .inited = 0},
    {.port = 12, .inited = 0},//A12
    
    {.port = 13, .inited = 0},//B3
    {.port = 14, .inited = 0},
    {.port = 15, .inited = 0},
    {.port = 16, .inited = 0},
    {.port = 17, .inited = 0},
    {.port = 18, .inited = 0},
    {.port = 19, .inited = 0},//B9
//    {.port = 20, .inited = 0},
//    {.port = 21,  .inited = 0},
//    {.port = 22,  .inited = 0},
//    {.port = 23,  .inited = 0},
//    {.port = 24,  .inited = 0},
//    {.port = 25,  .inited = 0},
//    {.port = 26,  .inited = 0},
//    {.port = 27,  .inited = 0},
//    {.port = 28,  .inited = 0},
//    {.port = 29,  .inited = 0},
//    {.port = 30, .inited = 0},
//    {.port = 31, .inited = 0},
//    {.port = 32, .inited = 0},
//    {.port = 33, .inited = 0},
//    {.port = 34, .inited = 0},
//    {.port = 35, .inited = 0},
//    {.port = 36, .inited = 0},
//    {.port = 37, .inited = 0},
//    {.port = 38, .inited = 0},
//    {.port = 39, .inited = 0},
//    {.port = 40, .inited = 0},
};
static int GPIO_COUNT = sizeof(GPIO_PORT) / sizeof(struct gpio_port_obj);


//enum {
//    MRS_GPIO_MODE_INPUT = 0,
//    MRS_GPIO_MODE_OUTPUT,
//};

//enum {
//    MRS_GPIO_PULL_DOWN  = 0,
//    MRS_GPIO_PULL_UP,
//};

//enum {
//    MRS_GPIO_LEVEL_LOW  = 0,
//    MRS_GPIO_LEVEL_HIGH,
//};

//enum {
//    MRS_GPIO_IRQ_NONE = 0,
//    MRS_GPIO_IRQ_RISE,
//    MRS_GPIO_IRQ_FALL
int mrs_gpio_init(int port, mrs_gpio_config_t config)
{
    int i = 0;

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port) {
            break;
        }
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }

    if (GPIO_PORT[i].inited == 1) {
        return 0;
    }
    
    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    
    gpio_init_t_def gpio_init;
    memset(&gpio_init,0,sizeof(gpio_init));      

    gpio_init.dir   = GPIO_OUTPUT;           
    gpio_init.pin   = gpio_pin;              
    gpio_init.speed = GPIO_HIGH_SPEED;         
    gpio_init.mode  = GPIO_MODE_DIGITAL; 
    
    if(config.pull_mode == MRS_GPIO_PULL_DOWN)
        gpio_init.pull = GPIO_PULL_DOWN;
    else if(config.pull_mode == MRS_GPIO_PULL_UP)
        gpio_init.pull = GPIO_PULL_UP;
    
    if(config.direction == MRS_GPIO_MODE_INPUT)
        gpio_init.dir = GPIO_INPUT;
    else if(config.direction == MRS_GPIO_MODE_OUTPUT)
        gpio_init.dir = GPIO_OUTPUT;      
    hal_gpio_init(gpio_port,&gpio_init);        
    
    if(config.intr_type == MRS_GPIO_IRQ_RISE){
        hal_gpio_pin_it_cfg(gpio_port,gpio_pin,GPIO_INT_RISING);
        hal_gpio_pin_it_en(gpio_port,gpio_pin,HAL_ENABLE);    
    }    
    else if(config.intr_type == MRS_GPIO_IRQ_FALL){
        hal_gpio_pin_it_cfg(gpio_port,gpio_pin,GPIO_INT_FALLING);
        hal_gpio_pin_it_en(gpio_port,gpio_pin,HAL_ENABLE);    
    }else{
        hal_gpio_pin_it_en(gpio_port,gpio_pin,HAL_DISABLE);    
    }
    GPIO_PORT[i].even = config.intr_type;
    GPIO_PORT[i].inited = 1;
    
    if(gpio_port == GPIOA_BASE){
        NVIC_SetPriority(GPIOA_IRQn,1);
        NVIC_EnableIRQ(GPIOA_IRQn);
    }else if (gpio_port == GPIOB_BASE){
        NVIC_SetPriority(GPIOB_IRQn,1);
        NVIC_EnableIRQ(GPIOB_IRQn);
    }
    return 0;
}

int mrs_gpio_set(int port, int value)
{
    int i = 0;

    if (value != 0 && value != 1) {
        return -1;
    }

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }
    
    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    if(value)
        hal_gpio_pin_set(gpio_port,gpio_pin);
    else
        hal_gpio_pin_reset(gpio_port,gpio_pin);
    return 0;
}

int mrs_gpio_get(int port, int *value)
{
    int i = 0;

    if (value == NULL) {
        return -1;
    }

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }
    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    *value = hal_gpio_pin_read(gpio_port,gpio_pin);
    return 0;
}

int mrs_gpio_irq_init(int port, int event, void (*irq_handler)(int id, int event))
{
    int i = 0;

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }
    GPIO_PORT[i].even = event;
    GPIO_PORT[i].irq_handler = irq_handler;
    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    if(GPIO_PORT[i].even == MRS_GPIO_IRQ_RISE){
        hal_gpio_pin_it_cfg(gpio_port,gpio_pin,GPIO_INT_RISING); 
    }    
    else if(GPIO_PORT[i].even == MRS_GPIO_IRQ_FALL){
        hal_gpio_pin_it_cfg(gpio_port,gpio_pin,GPIO_INT_FALLING);  
    }

    return 0;
}

int mrs_gpio_irq_enable(int port)
{
    int i = 0;

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }

    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    hal_gpio_pin_it_en(gpio_port,gpio_pin,HAL_ENABLE);  

    return 0;
}

int mrs_gpio_irq_disable(int port)
{
    int i = 0;

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }

    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    hal_gpio_pin_it_en(gpio_port,gpio_pin,HAL_DISABLE);  
   
    return 0;
}

int mrs_gpio_irq_set(int port, int event)
{
    int i = 0;

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }
    GPIO_PORT[i].even = event;
    uint32_t gpio_port  = GET_GPIO_PORT_BY_PORT(port);
    gpio_pin_t gpio_pin = (gpio_pin_t)GET_GPIO_PIN_BY_PORT(port);
    if(event == MRS_GPIO_IRQ_RISE){
        hal_gpio_pin_it_cfg(gpio_port,gpio_pin,GPIO_INT_RISING);   
    }    
    else if(event == MRS_GPIO_IRQ_FALL){
        hal_gpio_pin_it_cfg(gpio_port,gpio_pin,GPIO_INT_FALLING); 
    }
    return 0;
}

int mrs_gpio_set_debounce(int port, int debounce_us)
{
    int i = 0;

    for (i = 0; i < GPIO_COUNT; i++) {
        if (GPIO_PORT[i].port == port)
            break;
    }

    if (i >= GPIO_COUNT) {
        return -1;
    }

    return 0;
}

void GPIOA_IRQHandler()
{
    uint32_t int_sta = gpio_int_st_getf(GPIOA_BASE);
    
    for(int i = 0; i <= 12; i ++){
        if(int_sta & (1 << i)){
            if(GPIO_PORT[i].irq_handler != NULL)
                ((gpio_cb_fun)GPIO_PORT[i].irq_handler)(i,GPIO_PORT[i].even);
            gpio_int_st_setf(GPIOA_BASE, (1 << i));
        }
    }
    
}

void GPIOB_IRQHandler()
{
    uint32_t int_sta = gpio_int_st_getf(GPIOB_BASE);
    
    for(int i = 13; i <= 19; i ++){
        if(int_sta & (1 << (i-10))){
            if(GPIO_PORT[i].irq_handler != NULL)
                ((gpio_cb_fun)GPIO_PORT[i].irq_handler)(i,GPIO_PORT[i].even);
            gpio_int_st_setf(GPIOB_BASE, (1 << (i-10)));
        }
    }
}
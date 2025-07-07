#ifndef __LN_DRV_GPIO_H__
#define __LN_DRV_GPIO_H__

#include "stdint.h"

enum {
    MRS_GPIO_MODE_INPUT = 0,
    MRS_GPIO_MODE_OUTPUT,
};

enum {
    MRS_GPIO_PULL_DOWN  = 0,
    MRS_GPIO_PULL_UP,
};

enum {
    MRS_GPIO_LEVEL_LOW  = 0,
    MRS_GPIO_LEVEL_HIGH,
};

enum {
    MRS_GPIO_IRQ_NONE = 0,
    MRS_GPIO_IRQ_RISE,
    MRS_GPIO_IRQ_FALL
};

typedef struct {
    uint32_t direction;
    uint32_t pull_mode;
    uint32_t intr_type;
} mrs_gpio_config_t;

int mrs_gpio_init(int port, mrs_gpio_config_t config);
int mrs_gpio_set(int port, int value);
int mrs_gpio_get(int port, int *value);
int mrs_gpio_irq_init(int port, int event, void (*irq_handler)(int id, int event));
int mrs_gpio_irq_enable(int port);
int mrs_gpio_irq_disable(int port);
int mrs_gpio_irq_set(int port, int event);
int mrs_gpio_set_debounce(int port, int debounce_us);

#endif

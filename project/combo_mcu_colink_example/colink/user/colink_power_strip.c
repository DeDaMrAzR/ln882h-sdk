#include "colink_power_strip.h"


usr_plug_info_t g_plug_info = {0};

usr_plug_info_t *colink_plug_get_info(void)
{
    return &g_plug_info;
}


int colink_plug_init(void)
{
    g_plug_info.max_outlet = 1;

    return 0;
}



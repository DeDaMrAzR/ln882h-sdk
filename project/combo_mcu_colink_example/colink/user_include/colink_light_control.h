#ifndef COLINK_LIGHT_CONTROL_H
#define COLINK_LIGHT_CONTROL_H

enum {
    COLINK_LIGHT_MODE_NORMAL = 0,
    COLINK_LIGHT_MODE_NO_WIFI,
    COLINK_LIGHT_MODE_NO_SERVER,
    COLINK_LIGHT_MODE_UNREGISTER,
    COLINK_LIGHT_MODE_UPGRADE,
    COLINK_LIGHT_MODE_BLE_PAIR,
    COLINK_LIGHT_MODE_AP_PAIR,
    COLINK_LIGHT_MODE_FACTORY,
    COLINK_LIGHT_MODE_POWER_VERIFY_OK,
    COLINK_LIGHT_MODE_POWER_VERIFY_FAIL,
    COLINK_LIGHT_MODE_PLUG_ON,
    COLINK_LIGHT_MODE_PLUG_OFF,
    COLINK_LIGHT_MODE_MAX,
};

int colink_light_set_backlight(uint8_t on_off);
int colink_light_set_conn_state(void);
int colink_light_set_mode(unsigned char mode);
int colink_light_control_init(void);

#endif


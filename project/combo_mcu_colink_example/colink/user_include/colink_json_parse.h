#ifndef COLINK_JSON_PARSE_H
#define COLINK_JSON_PARSE_H

#include <stdint.h>

enum {
    COLINK_APP_CMD_NET_UPD,
    COLINK_APP_CMD_LAN,
    COLINK_APP_CMD_UDP,
    COLINK_APP_CMD_BLE,
};

int colink_cmd_json_packet(char *cmd, char **data);
int colink_cmd_json_parse(char *data, uint8_t type);
int colink_lan_json_parse(char *data);

//int conlin_light_hw_cfg_parse(char *data,  uint8_t*mode, uint8_t *ch);

#endif

#ifndef COLINK_JSON_PARSE_H
#define COLINK_JSON_PARSE_H

#include <stdint.h>

enum {
    COLINK_APP_CMD_NET_UPDATE,
    COLINK_APP_CMD_NET_PWR_GET,
    COLINK_APP_CMD_LAN,
    COLINK_APP_CMD_UNKNOWN,
};

int colink_cmd_json_packet(char *cmd, char **data);
int colink_power_data_json_parse(char * data, char *seq);
int colink_cmd_json_parse(char *data, char *seq, uint8_t type);
int colink_lan_json_parse(char *data);
//int conlin_light_hw_cfg_parse(char *data,  uint8_t*mode, uint8_t *ch);

#endif

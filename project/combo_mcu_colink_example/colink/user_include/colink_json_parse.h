#ifndef COLINK_JSON_PARSE_H
#define COLINK_JSON_PARSE_H

#include <stdint.h>

int colink_fw_ver_json_packet(char **data);
int colink_startup_json_packet(char **data);
int colink_light_json_packet(char **data);
int colink_net_json_parse(char *data);
int colink_lan_json_packet(char **data);
int colink_lan_json_parse(char *data);
int colink_rhythm_json_parse(char *data);
//int conlin_light_hw_cfg_parse(char *data,  uint8_t*mode, uint8_t *ch);

#endif

#ifndef COLINK_JSON_PARSE_H
#define COLINK_JSON_PARSE_H


int colink_fw_ver_json_packet(char **data);
int colink_startup_json_packet(char **data);
int colink_light_json_packet(char **data);
int colink_net_json_parse(char *data);
int colink_lan_json_packet(char **data);
int colink_lan_json_parse(char *data);
int colink_rhythm_json_parse(char *data);

#endif

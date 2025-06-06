
#ifndef _NET_CONFIG_H_
#define _NET_CONFIG_H_

#include <stdint.h>
#include <stdbool.h>
#include "netif/ethernetif.h"


void netconfig_manager(void);
void netconfig_info_parser(char *data, uint16_t data_len);

//void netconfig_send_successful(void);

void wifi_connected_callback(void * arg);
void wifi_disconnected_callback(void * arg);
//void netdev_get_ip_callback(struct netif *nif);


#endif // _NET_CONFIG_H_

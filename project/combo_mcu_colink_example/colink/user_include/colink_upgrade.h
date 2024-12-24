#ifndef __COLINK_UPGRADE_H__
#define __COLINK_UPGRADE_H__

#include "colink_profile.h"

enum {
    COLINK_UPGRADE_IDLE = 0,
    COLINK_UPGRADE_RUNING,
    COLINK_UPGRADE_FINISH,
};
void colinkUpgradeRequest(char *new_ver, ColinkOtaInfo file_list[], uint8_t file_num, char *sequence);
void colinkSetUpgradeState(int state);
int colinkGetUpgradeState(void);

#endif

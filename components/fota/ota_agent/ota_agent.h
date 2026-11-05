#ifndef __OTA_API_H__
#define __OTA_API_H__

#include "ota_err.h"
#include "ota_types.h"
#include "ota_port.h"
#include "flash_partition_mgr.h"

/**
 * NOTE: the jump callback is invoked as:
 *        jump_to_app(cache_base, app_virtual_offset)
 *
 * cache_base       : flash offset which the XIP cache window starts from.
 *                    0                -> image runs from the APP  partition,
 *                    APP2.start-APP.start -> image runs from the APP2 partition.
 *                    The APP image is ALWAYS linked at
 *                    (CACHE_FLASH_BASE + APP.start + IMAGE_HEADER_SIZE), running
 *                    from APP2 only shifts the cache window, not the link address.
 * app_virtual_offset : virtual image body offset, = partition.start + sizeof(image_hdr_t).
 */
typedef void (*jump_to_app_t)(uint32_t cache_base, uint32_t app_virtual_offset);

int ota_boot_upgrade_agent(jump_to_app_t jump_to_app);

/* --------------------- A/B slot(APP+APP2) OTA APIs (app side) --------------------- */

typedef struct {
    uint32_t    state;          /*< NVDS NV1 upg state, one of UPG_STATE_AB_* */
    uint8_t     active_slot;    /*< slot which boot considers as running */
    uint8_t     try_slot;       /*< slot being tried, OTA_AB_SLOT_NONE if none */
    uint8_t     try_cnt;        /*< boot retry counter of the unconfirmed image */
    uint8_t     running_slot;   /*< slot the firmware is REALLY executing from(this boot) */
} ota_ab_status_t;

/**
 * @brief whether the A/B layout(APP + APP2 partitions) is available.
 */
int         ota_ab_is_supported(void);

/**
 * @brief which slot the running firmware is executing from.
 * @note  derived from the XIP cache base register configured by 2nd boot,
 *        it is the ground truth of THIS boot.
 * @return OTA_AB_SLOT_APP(0) / OTA_AB_SLOT_APP2(1).
 */
uint8_t     ota_ab_running_slot(void);

/**
 * @brief read current A/B OTA status.
 * @return OTA_ERR_NONE on success.
 */
int         ota_ab_get_status(ota_ab_status_t *status);

/**
 * @brief request 2nd boot to try the image stored in "target_slot".
 *        called by the download task AFTER the image has been fully written
 *        and verified(header + body crc32) in the target slot.
 *        reboot is left to the caller.
 * @return OTA_ERR_NONE on success.
 */
int         ota_ab_request_try(uint8_t target_slot);

/**
 * @brief confirm the running image(trial passed).
 *        the app calls it after its self-check is OK, then the image becomes
 *        the confirmed one and the retry counter is cleared.
 * @return OTA_ERR_NONE on success, OTA_ERR_UPG_STATE if not in UPG_STATE_AB_TRYING.
 */
int         ota_ab_confirm(void);

/**
 * @brief request rollback to the other slot(the previous firmware).
 *        the app calls it when anomaly is detected after an OTA.
 *        2nd boot verifies the other slot image before jumping to it, if the
 *        image is invalid, boot stays on the current slot(safety first).
 *        reboot is left to the caller: ota_ab_rollback(); ln_chip_reboot();
 * @return OTA_ERR_NONE on success.
 */
int         ota_ab_rollback(void);

/**
 * @brief enable/disable the "OTA_AB_MAX_BOOT_RETRY boots without confirm ->
 *        automatic rollback" logic in 2nd boot.
 *        DISABLED by default(erased NVDS sets OTA_AB_FLAG_AUTO_RB_DIS): a customer
 *        device on an unstable power supply may power-cycle rapidly several times
 *        inside the trying window, which is not a firmware fault and must not
 *        cause a rollback. Enable it only when the app is confident it can always
 *        reach the post-boot self-check(ota_ab_confirm/ota_ab_rollback).
 * @param[in] enable  LN_TRUE to enable, LN_FALSE to disable.
 * @return OTA_ERR_NONE on success.
 */
int         ota_ab_auto_rollback_enable(uint8_t enable);

/**
 * @brief whether the automatic rollback(N boots without confirm) is enabled.
 * @return LN_TRUE(enabled) / LN_FALSE(disabled, the default).
 */
int         ota_ab_auto_rollback_is_enabled(void);

#endif /* __OTA_API_H__ */

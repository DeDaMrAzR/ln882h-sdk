#ifndef __OTA_TYPES_H__
#define __OTA_TYPES_H__

#include "ln_types.h"

typedef enum {
    IMAGE_ATTACHE           = 0u,        /*< it's an attache drvice image */
	IMAGE_TYPE_ORIGINAL     = 1u,        /*< it's an original image */
	IMAGE_TYPE_ORIGINAL_XZ  = 2u,        /*< it's an original image which is zipped */
	IMAGE_TYPE_DIFF         = 3u,        /*< it's a diff image */
	IMAGE_TYPE_DIFF_XZ      = 4u,        /*< it's a diff image which is zipped */
    IMAGE_TYPE_PLACE = 0x12345678,       /*< make different IDEs compatible */
} image_type_t;

typedef struct {
	uint8_t           ver_major;         /*< major version number */
	uint8_t           ver_minor;         /*< minor version number */
} image_ver_t;

typedef struct  {
	image_type_t      image_type;        /*< what's the image type */
	image_ver_t       ver;               /*< image version number */
	image_ver_t       ver_diff_depend;   /*< which version of the file that diff image depend on */
    uint32_t          img_size_orig;     /*< size of original image  */
    uint32_t          img_size_orig_xz;  /*< size of original image which is zipped */
    uint32_t          img_size_diff;     /*< size of diff image */
    uint32_t          img_size_diff_xz;  /*< size of diff image which is zippede */
    uint32_t          img_crc32_orig;    /*< checksum of original image  */
    uint32_t          img_crc32_orig_xz; /*< checksum of original image which is zipped */
    uint32_t          img_crc32_diff;    /*< checksum of diff image */
    uint32_t          img_crc32_diff_xz; /*< checksum of diff image which is zippede */
    uint8_t           res[212];          /*< reserved space */
    uint32_t          header_crc32;      /*< checksum of the image header except for itself */
} image_hdr_t;

typedef enum {
	UPG_STATE_DOWNLOAD_ING  = 0u,        /*< ota image downloading */
    UPG_STATE_DOWNLOAD_OK   = 1u,        /*< ota image download finish and check success */
	UPG_STATE_RESTORE_ING   = 2u,        /*< ota image restoring */
	UPG_STATE_RESTORE_OK    = 3u,        /*< ota image restore finish and check success */
    UPG_STATE_RESTORE_FILED = 4u,        /*< ota image restore filed */
    UPG_STATE_REPORT_OK     = 5u,        /*< ota remote server was notified of the result successfully */

    /* ---- A/B slot(APP + APP2) OTA states, see ota_agent.c for the state machine ---- */
    UPG_STATE_AB_NORMAL        = 0x10u, /*< running a confirmed image, no pending try */
    UPG_STATE_AB_TRYING        = 0x11u, /*< booting an unconfirmed image, waiting app confirm */
    UPG_STATE_AB_ROLLBACK_REQ  = 0x12u, /*< app requests rollback to the other slot */
    UPG_STATE_AB_REQ_TRY       = 0x13u, /*< new image downloaded&verified in inactive slot, request boot to try it */
    UPG_STATE_PLACE = 0x12345678,        /*< make different IDEs compatible */
} upg_state_t;

/* A/B slot index */
#define OTA_AB_SLOT_APP         (0u)    /*< slot 0: APP  partition */
#define OTA_AB_SLOT_APP2        (1u)    /*< slot 1: APP2 partition */
#define OTA_AB_SLOT_NONE        (0xFFu) /*< no slot */

/* A/B OTA control block, stored in NVDS NV14_OTA_AB_INFO(4Bytes, one single write).
 * All fields are updated together by one flash-write, so the block is committed
 * atomically from the power-loss point of view(NVDS ping-pong sectors).
 */
typedef struct {
    uint8_t  active_slot;   /*< slot which boot considers as the running/confirmed one */
    uint8_t  try_slot;      /*< slot whose image is being tried, OTA_AB_SLOT_NONE if none */
    uint8_t  try_cnt;       /*< how many times boot has (re)started the unconfirmed image */
    uint8_t  flags;         /*< feature switches, see OTA_AB_FLAG_*, erased NVDS reads 0xFF */
} ota_ab_ctrl_t;

typedef union {
    ota_ab_ctrl_t   ctrl;
    uint32_t        value;
} ota_ab_ctrl_u;

/* NV14 flags(byte [31:24]):
 * OTA_AB_FLAG_AUTO_RB_DIS: set = DISABLE the "try_cnt >= OTA_AB_MAX_BOOT_RETRY
 * forced rollback" logic in 2nd boot. Erased NVDS reads 0xFF, so the flag is SET
 * and the feature is DISABLED by default; the app decides whether to enable it
 * via ota_ab_auto_rollback_enable(LN_TRUE). Rationale: with an unstable customer
 * power supply the device may power-cycle rapidly several times inside the trying
 * window, which is NOT a firmware fault and must not cause a rollback.
 */
#define OTA_AB_FLAG_AUTO_RB_DIS    (0x01u)

/* max boot retries of an unconfirmed image before automatic rollback */
#ifndef OTA_AB_MAX_BOOT_RETRY
#define OTA_AB_MAX_BOOT_RETRY   (3u)
#endif


#endif /*< __OTA_TYPES_H__ */



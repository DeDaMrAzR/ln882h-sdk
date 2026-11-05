
#include "flash_partition_table.h"
#include "hal/hal_flash.h"
#include "netif/ethernetif.h"

#include "ota_agent.h"
#include "ota_port.h"
#include "ota_image.h"
#include "ota_types.h"
// #include "ln_kv_api.h"
#include "ln_nvds.h"

#include "utils/reboot_trace/reboot_trace.h"
#include "utils/debug/ln_assert.h"
#include "utils/debug/log.h"
#include "osal/osal.h"

#include "httpsclient.h"
#include "httpsclient_wrapper.h"
#include "httpsclient_debug.h"

#include "ln_at.h"

#define KV_OTA_UPG_STATE           ("kv_ota_upg_state")
#define HTTP_OTA_DEMO_STACK_SIZE   (1024 * 16)

#define SECTOR_SIZE_4KB            (1024 * 4)

static char g_http_uri_buff[512] = "http://192.168.122.48:9090/ota-images/otaimage-v1.3.bin";

// a block to save http data.
static char *temp4K_buf    = NULL;
static int   temp4k_offset = 0;

// where to save OTA data in flash.
static int32_t flash_ota_start_addr  = 0;
static int32_t flash_ota_offset      = 0;
static uint32_t flash_ota_part_size  = 0;
static uint8_t  ota_target_slot      = 0;   /* OTA_AB_SLOT_APP/OTA_AB_SLOT_APP2, unused in legacy mode */
static uint8_t  ota_is_ab_mode       = 0;
static uint8_t is_persistent_started = LN_FALSE;
static uint8_t is_ready_to_verify    = LN_FALSE;
static uint8_t is_precheck_ok        = LN_FALSE;
static OS_Thread_t g_httpota_thread;
static uint8_t httpc_ota_started = 0;

static ln_at_err_t ln_at_set_http_ota(uint8_t para_num, const char *name);
static ln_at_err_t ln_at_help_http_ota(const char *name);
static ln_at_err_t ln_at_get_ota_ab_status(const char *name);
static ln_at_err_t ln_at_exec_ota_ab_confirm(const char *name);
static ln_at_err_t ln_at_help_ota_ab_confirm(const char *name);
static ln_at_err_t ln_at_exec_ota_ab_rollback(const char *name);
static ln_at_err_t ln_at_help_ota_ab_rollback(const char *name);

/**
 * @brief resolve where the downloaded image should be stored.
 *        A/B layout(APP+APP2) : the inactive slot, the running firmware is never touched.
 *        legacy layout(APP+OTA): the OTA temp partition.
 * @return LN_TRUE on success.
 */
static int ota_download_target_init(void)
{
    partition_info_t info;
    uint8_t          active_slot = OTA_AB_SLOT_APP;

    if (LN_TRUE == ota_ab_is_supported()) {
        ota_is_ab_mode = LN_TRUE;

        /* the active slot is the one this firmware is running from(the XIP cache
           base is configured by 2nd boot before the jump, it is the ground truth). */
        active_slot = ota_ab_running_slot();
        ota_target_slot = (OTA_AB_SLOT_APP == active_slot) ? OTA_AB_SLOT_APP2 : OTA_AB_SLOT_APP;

        if (LN_TRUE != ln_fetch_partition_info(
                (OTA_AB_SLOT_APP == ota_target_slot) ? PARTITION_TYPE_APP : PARTITION_TYPE_APP2, &info)) {
            LOG(LOG_LVL_ERROR, "[%s:%d] fetch target partition failed.\r\n", __func__, __LINE__);
            return LN_FALSE;
        }
    } else {
        ota_is_ab_mode = LN_FALSE;
        ota_target_slot = OTA_AB_SLOT_APP;

        /* legacy layout: download into the OTA temp partition only, never the
           running APP partition. */
        if (LN_TRUE != ln_fetch_partition_info(PARTITION_TYPE_OTA, &info)) {
            LOG(LOG_LVL_ERROR, "[%s:%d] neither APP2(A/B) nor OTA(legacy) partition found.\r\n", __func__, __LINE__);
            return LN_FALSE;
        }
    }

    flash_ota_start_addr = info.start_addr;
    flash_ota_part_size  = info.size;
    LOG(LOG_LVL_INFO, "[%s] download to %s slot%d @0x%08x, size 0x%08x\r\n", __func__,
            ota_is_ab_mode ? "A/B" : "legacy", ota_target_slot, flash_ota_start_addr, flash_ota_part_size);
    return LN_TRUE;
}

/**
 * @brief Pre-check the image file to be downloaded.
 *
 * @attention None
 *
 * @param[in]  app_offset  The flash offset of the RUNNING image(APP or APP2 slot).
 * @param[in]  ota_hdr     pointer to the image header just downloaded(to be stored).
 *
 * @return  whether the check is successful.
 * @retval  #LN_TRUE     successful.
 * @retval  #LN_FALSE    failed.
 */
static int ota_download_precheck(uint32_t app_offset, image_hdr_t * ota_hdr)
{
    image_hdr_t *app_hdr = NULL;

    if (NULL == (app_hdr = OS_Malloc(sizeof(image_hdr_t)))) {
        LOG(LOG_LVL_ERROR, "[%s:%d] malloc failed.\r\n", __func__, __LINE__);
        return LN_FALSE;
    }

    if ( OTA_ERR_NONE != image_header_fast_read(app_offset, app_hdr) ) {
        LOG(LOG_LVL_ERROR, "failed to read running image header.\r\n");
        goto ret_err;
    }

    if ((ota_hdr->image_type == IMAGE_TYPE_ORIGINAL) || \
        (ota_hdr->image_type == IMAGE_TYPE_ORIGINAL_XZ)) 
    {
        // // check version: the new image must differ from the running one.
        // if (((ota_hdr->ver.ver_major << 8) + ota_hdr->ver.ver_minor) == \
        //     ((app_hdr->ver.ver_major << 8) + app_hdr->ver.ver_minor)) {
        //     LOG(LOG_LVL_ERROR, "[%s:%d] same version, do not upgrade!\r\n", __func__, __LINE__);
        //     goto ret_err;
        // }

        // check file size: must fit in the download target partition(resolved in
        // ota_download_target_init: inactive slot in A/B mode, OTA partition in legacy mode).
        if (((ota_hdr->img_size_orig + sizeof(image_hdr_t)) > flash_ota_part_size) || \
            ((ota_hdr->img_size_orig_xz + sizeof(image_hdr_t)) > flash_ota_part_size)) {
            LOG(LOG_LVL_ERROR, "[%s:%d] size check failed.\r\n", __func__, __LINE__);
            goto ret_err;
        }
    } else {
        //image type not support!
        goto ret_err;
    }

    OS_Free(app_hdr);
    return LN_TRUE;
    
    ret_err:
    OS_Free(app_hdr);
    return LN_FALSE;
}

static int ota_persistent_start(void)
{
    if ( NULL == temp4K_buf ) {
        temp4K_buf = OS_Malloc(SECTOR_SIZE_4KB);
        if ( NULL == temp4K_buf) {
            LOG_EMSG("failed to alloc 4KB!!!\r\n");
            return LN_FALSE;
        }
        memset(temp4K_buf, 0, SECTOR_SIZE_4KB);
    }

    if (LN_TRUE != ota_download_target_init()) {
        return LN_FALSE;
    }

    temp4k_offset = 0;
    flash_ota_offset = 0;
    is_persistent_started = LN_TRUE;
    return LN_TRUE;
}

/**
 * @brief Save block to flash.
 *
 * @param buf
 * @param buf_len
 * @return return LN_TRUE on success, LN_FALSE on failure.
 */
static int ota_persistent_write(const char *buf, const int32_t buf_len)
{
    int part_len = 0; // [0, 1, 2, ..., 4K-1], 0, 1, 2, ..., (part_len-1)

    if (!is_persistent_started) {
        return LN_TRUE;
    }

    if (temp4k_offset + buf_len < SECTOR_SIZE_4KB) {
        // just copy all buf data to temp4K_buf
        memcpy(temp4K_buf + temp4k_offset, buf, buf_len);
        temp4k_offset += buf_len;
        part_len = 0;
    } else {
        // just copy part of buf to temp4K_buf
        part_len = temp4k_offset + buf_len - SECTOR_SIZE_4KB;
        memcpy(temp4K_buf + temp4k_offset, buf, buf_len - part_len);
        temp4k_offset += buf_len - part_len;
    }

    if (temp4k_offset >= (SECTOR_SIZE_4KB) ) {
        // write to flash
        LOG(LOG_LVL_INFO, "write at flash: 0x%08x\r\n", flash_ota_start_addr + flash_ota_offset);
        
        if(flash_ota_offset == 0) {
            /* in A/B mode, compare with the RUNNING image, not the fixed APP partition */
            uint32_t running_offset = APP_SPACE_OFFSET;
            if (ota_is_ab_mode) {
                partition_info_t info;
                uint8_t running_slot = ota_ab_running_slot();
                if ((LN_TRUE == ln_fetch_partition_info((OTA_AB_SLOT_APP == running_slot) ? PARTITION_TYPE_APP : PARTITION_TYPE_APP2, &info))) {
                    running_offset = info.start_addr;
                }
            }
            if (LN_TRUE != ota_download_precheck(running_offset, (image_hdr_t *) temp4K_buf)) {
                LOG(LOG_LVL_INFO, "ota download precheck failed!\r\n");
                is_precheck_ok = LN_FALSE;
                return LN_FALSE;
            }
            is_precheck_ok = LN_TRUE;
        }
        
        hal_flash_erase(flash_ota_start_addr + flash_ota_offset, SECTOR_SIZE_4KB);
        hal_flash_program(flash_ota_start_addr + flash_ota_offset, SECTOR_SIZE_4KB, (uint8_t *)temp4K_buf);

        flash_ota_offset += SECTOR_SIZE_4KB;
        memset(temp4K_buf, 0, SECTOR_SIZE_4KB);
        temp4k_offset = 0;
    }

    if (part_len > 0) {
        memcpy(temp4K_buf + temp4k_offset, buf + (buf_len - part_len), part_len);
        temp4k_offset += part_len;
    }

    return LN_TRUE;
}

/**
 * @brief save last block and clear flags.
 * @return return LN_TRUE on success, LN_FALSE on failure.
 */
static int ota_persistent_finish(void)
{
    if (!is_persistent_started) {
        return LN_FALSE;
    }

    // write to flash
    LOG(LOG_LVL_INFO, "write at flash: 0x%08x\r\n", flash_ota_start_addr + flash_ota_offset);
    hal_flash_erase(flash_ota_start_addr + flash_ota_offset, SECTOR_SIZE_4KB);
    hal_flash_program(flash_ota_start_addr + flash_ota_offset, SECTOR_SIZE_4KB, (uint8_t *)temp4K_buf);

    OS_Free(temp4K_buf);
    temp4K_buf = NULL;
    temp4k_offset = 0;

    flash_ota_offset = 0;
    is_persistent_started = LN_FALSE;
    return LN_TRUE;
}

static int http_get_callback(const char *recvbuf, int32_t recvbuf_len, int32_t total_bytes, int8_t is_recv_finished)
{
    if (!is_recv_finished) {
        if (LN_TRUE != ota_persistent_write(recvbuf, recvbuf_len)) {
            return -1;
        }
    } else {
        ota_persistent_finish();
        is_ready_to_verify = LN_TRUE;
        LOG_I("cb info: recv %d finished, no more data to deal with.\r\n", total_bytes);
    }
    return recvbuf_len;
}

/**
 * @brief check ota image header, body.
 * @return return LN_TRUE on success, LN_FALSE on failure.
 */
static int ota_verify_download(void)
{
    image_hdr_t ota_header;

    if ( OTA_ERR_NONE != image_header_fast_read(flash_ota_start_addr, &ota_header) ) {
        LOG(LOG_LVL_ERROR, "failed to read ota header.\r\n");
        return LN_FALSE;
    }

    if ( OTA_ERR_NONE != image_header_verify(&ota_header) ) {
        LOG(LOG_LVL_ERROR, "failed to verify ota header.\r\n");
        return LN_FALSE;
    }

    if ( OTA_ERR_NONE != image_body_verify(flash_ota_start_addr, &ota_header)) {
        LOG(LOG_LVL_ERROR, "failed to verify ota body.\r\n");
        return LN_FALSE;
    }

    LOG(LOG_LVL_INFO, "Succeed to verify OTA image content.\r\n");
    return LN_TRUE;
}

static int update_ota_state(void)
{
    if (ota_is_ab_mode) {
        /* A/B mode: image has been verified in the inactive slot, ask 2nd boot to
           try it. reboot is done by the caller. */
        if (OTA_ERR_NONE != ota_ab_request_try(ota_target_slot)) {
            LOG(LOG_LVL_ERROR, "ota_ab_request_try failed!\r\n");
            return LN_FALSE;
        }
        return LN_TRUE;
    }

    /* legacy mode */
    if (NVDS_ERR_OK != ln_nvds_set_ota_upg_state(UPG_STATE_DOWNLOAD_OK)) {
        LOG(LOG_LVL_ERROR, "[%s:%d] set upg state failed.\r\n", __func__, __LINE__);
        return LN_FALSE;
    }
    return LN_TRUE;
}

static void http_ota_entry(void *params)
{
    int ret_code = 0;
    HTTP_INFO *http_info = NULL;
    char *url_str = NULL;
    int recv_total = 0;

    while(!netdev_got_ip()){
        OS_MsDelay(500);
    }
    
    LOG_IMSG("http start.!!!\r\n");
    while(1) {

        if (NULL == (http_info = httpinfo_new())) {
            LOG_EMSG("malloc for @http_info failed.\r\n");
            ret_code = -1;
            goto flag_exit;
        }

        if (0 != http_init(&http_info, FALSE)) {
            LOG_EMSG("http init failed.!!!\r\n");
            ret_code = -1;
            goto flag_err;
        }

        url_str = g_http_uri_buff;

        if (LN_TRUE == ota_persistent_start()) {
            recv_total = http_get_with_callback(http_info, url_str, http_get_callback);
        }

        if (recv_total > 0) {
            LOG_I("total received %d bytes.\r\n", recv_total);
            ret_code = 0;
        } 
        else if((recv_total < 0) && (is_precheck_ok != LN_TRUE)) {
            ret_code = -2;
        } 
        else {
            ret_code = -1;
            LOG_EMSG("http_get error!!!\r\n");
        }

        http_close(http_info);

flag_err:
        httpinfo_delete(http_info);

flag_exit:

        OS_SecDelay(5);
        if (ret_code != 0) {
            if (ret_code == -2) {
                break;
            } else {
                // retry if something is wrong.
                LOG_EMSG("http client is restart...\r\n");
            }
        } else {
            // just download once if everything is ok.
            break;
        }
    }

    LOG_IMSG("http client job done, exit...\r\n");
    if (LN_TRUE == is_precheck_ok)
    {
        /* Reboot unconditionally once the download phase is over, whatever the
           verify/commit result is: the OTA flow may have deinit'd other modules
           to free resources for the download, the system is no longer fully
           functional and must be restored by a reboot.
           On commit failure no NVDS state was written(or only NV14, which is
           ignored while NV1 still holds the old state), so 2nd boot simply
           starts the current active firmware again. */
        if ( (LN_TRUE == is_ready_to_verify) && (LN_TRUE == ota_verify_download()) ) {
            if (LN_TRUE == update_ota_state()) {
                LOG_IMSG("ota request committed, rebooting...\r\n");
            } else {
                LOG_EMSG("ota state commit failed, reboot to restore the system.\r\n");
            }
        } else {
            LOG_EMSG("ota image invalid/incomplete, reboot to restore the system.\r\n");
        }
        OS_MsDelay(100); // wait for log flush
        ln_chip_reboot();
    }

    httpc_ota_started = 0;
    OS_ThreadDelete(NULL);
}

static const char *ota_ab_state_str(uint32_t state)
{
    switch (state) {
        case UPG_STATE_AB_NORMAL:       return "AB_NORMAL(running confirmed image)";
        case UPG_STATE_AB_TRYING:       return "AB_TRYING(unconfirmed image running)";
        case UPG_STATE_AB_ROLLBACK_REQ: return "AB_ROLLBACK_REQ(rollback requested)";
        case UPG_STATE_AB_REQ_TRY:      return "AB_REQ_TRY(try new image requested)";
        case UPG_STATE_DOWNLOAD_ING:    return "LEGACY_DOWNLOAD_ING";
        case UPG_STATE_DOWNLOAD_OK:     return "LEGACY_DOWNLOAD_OK";
        case UPG_STATE_RESTORE_ING:     return "LEGACY_RESTORE_ING";
        case UPG_STATE_RESTORE_OK:      return "LEGACY_RESTORE_OK";
        case UPG_STATE_RESTORE_FILED:   return "LEGACY_RESTORE_FILED";
        case UPG_STATE_REPORT_OK:       return "LEGACY_REPORT_OK";
        default:                        return "UNKNOWN/first-boot";
    }
}

static ln_at_err_t ln_at_get_ota_ab_status(const char *name)
{
    ota_ab_status_t st;

    if (LN_TRUE != ota_ab_is_supported()) {
        ln_at_printf("%s: legacy layout, A/B not supported.\r\n", name);
        ln_at_printf(LN_AT_RET_OK_STR);
        return LN_AT_ERR_NONE;
    }

    if (OTA_ERR_NONE != ota_ab_get_status(&st)) {
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_COMMON;
    }

    ln_at_printf("%s: state=0x%08x(%s)\r\n", name, st.state, ota_ab_state_str(st.state));
    ln_at_printf("%s: running=slot%d active=slot%d try=slot%d(cnt=%d)\r\n", name,
                 st.running_slot, st.active_slot, st.try_slot, st.try_cnt);
    ln_at_printf("%s: auto-rollback(3-boot retry)=%s\r\n", name,
                 (LN_TRUE == ota_ab_auto_rollback_is_enabled()) ? "enabled" : "disabled(default)");
    ln_at_printf("%s: slot0=APP@0x%08x slot1=APP2@0x%08x\r\n", name,
                 APP_SPACE_OFFSET, APP2_SPACE_OFFSET);
    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_at_exec_ota_ab_confirm(const char *name)
{
    int err = ota_ab_confirm();

    if (OTA_ERR_NONE != err) {
        ln_at_printf("%s: confirm failed, err=%d(not in TRYING state?).\r\n", name, err);
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_COMMON;
    }

    ln_at_printf("%s: image confirmed.\r\n", name);
    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_at_help_ota_ab_confirm(const char *name)
{
    ln_at_printf("%s\r\n", name);
    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_at_exec_ota_ab_rollback(const char *name)
{
    int err = ota_ab_rollback();

    if (OTA_ERR_NONE != err) {
        ln_at_printf("%s: rollback failed, err=%d(other slot image invalid?).\r\n", name, err);
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_COMMON;
    }

    ln_at_printf("%s: rollback requested, rebooting...\r\n", name);
    OS_MsDelay(100); // wait for log flush
    ln_chip_reboot();
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_at_help_ota_ab_rollback(const char *name)
{
    ln_at_printf("%s\r\n", name);
    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_at_help_http_ota(const char *name)
{
    ln_at_printf("%s=<uri>\r\n", name);
    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;
}

static ln_at_err_t ln_at_set_http_ota(uint8_t para_num, const char *name)
{
    uint16_t len = 0;
    uint8_t para_index = 1;
    bool is_default = false;
    char *in_uri = NULL;

    if (httpc_ota_started == 1)
    {
        ln_at_printf(LN_AT_RET_ERR_STR);
        ln_at_printf("%s The ota task has been started!\r\n", name);
        return LN_AT_ERR_COMMON;
    }
    httpc_ota_started = 1;

    LOG(LOG_LVL_INFO, "name:%s, pnum:%d\r\n", name, para_num);

    if (!name || (para_num > 2))
    {
        return LN_AT_ERR_PARAM;
    }

    if(LN_AT_PSR_ERR_NONE != ln_at_parser_get_str_param(para_index++, &is_default, &in_uri))
    {
        ln_at_printf(LN_AT_RET_ERR_STR);
        return LN_AT_ERR_PARSE;
    }

    if (in_uri == NULL) {
        goto __exit;
    }

    memset(g_http_uri_buff, 0x0, sizeof(g_http_uri_buff));

    len = strlen(in_uri);
    if (len >= sizeof(g_http_uri_buff))
    {
        goto __exit;
    }

    LOG(LOG_LVL_INFO, "Input http url:%s; len:%d\r\n", in_uri, len);

    strncpy(g_http_uri_buff, in_uri, len);

    if (OS_OK != OS_ThreadCreate(&g_httpota_thread, "http_ota", http_ota_entry, NULL, OS_PRIORITY_NORMAL, HTTP_OTA_DEMO_STACK_SIZE))
    {
        goto __exit;
    }

    ln_at_printf(LN_AT_RET_OK_STR);
    return LN_AT_ERR_NONE;

__exit:
    httpc_ota_started = 0;
    ln_at_printf(LN_AT_RET_ERR_STR);
    return LN_AT_ERR_COMMON;
}

LN_AT_CMD_REG(START_HTTPC_OTA, NULL, ln_at_set_http_ota, ln_at_help_http_ota, NULL);
LN_AT_CMD_REG(OTA_STATUS, ln_at_get_ota_ab_status, NULL, NULL, NULL);
LN_AT_CMD_REG(OTA_CONFIRM, NULL, NULL, ln_at_help_ota_ab_confirm, ln_at_exec_ota_ab_confirm);
LN_AT_CMD_REG(OTA_ROLLBACK, NULL, NULL, ln_at_help_ota_ab_rollback, ln_at_exec_ota_ab_rollback);

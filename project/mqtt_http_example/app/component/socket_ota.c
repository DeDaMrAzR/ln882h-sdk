/**
 * @file socket_ota.c
 * @brief 云端触发 OTA 实现：HTTP 流式下载 → OTA 分区 → 镜像校验 → 重启。
 *
 * 参考 components/ln_at_cmd/ota/ln_at_cmd_ota.c(AT 触发版)：
 *  - 4KB 缓冲对齐写 flash(攒满一扇区再擦写)
 *  - 首个扇区落盘前做镜像头预检(版本须不同 + 大小不超分区)，预检失败即终止
 *  - 下载完 image_header_verify + image_body_verify(整包 CRC32)
 *  - 置 NVDS UPG_STATE_DOWNLOAD_OK → ln_chip_reboot()，bootloader 搬运生效
 * 区别：入口为 onenet.c 的 ota/inform 下发 URL(非 AT 命令)；失败重试有限次。
 */

#include "socket_ota.h"
#include "socket_app_config.h"

#if SOCK_OTA_EN

#include "flash_partition_table.h"
#include "hal/hal_flash.h"
#include "netif/ethernetif.h"

#include "ota_port.h"
#include "ota_image.h"
#include "ota_types.h"
#include "ln_nvds.h"

#include "utils/reboot_trace/reboot_trace.h"
#include "utils/debug/log.h"
#include "osal/osal.h"
#include "ln_utils.h"

#include "httpsclient.h"

/*===========================================================================*/
/* 状态                                                                       */
/*===========================================================================*/
#define OTA_SECTOR_SIZE   (1024u * 4u)

static char        g_ota_url[SOCK_OTA_URL_MAX];
static OS_Thread_t g_ota_thread;

static char       *s_4k_buf       = NULL;   /* 扇区缓冲(攒满 4K 再擦写) */
static int         s_4k_offset    = 0;
static uint32_t    s_flash_offset = 0;
static volatile bool s_started    = false;  /* 下载任务运行中(重入保护) */
static bool        s_ready_verify = false;
static bool        s_precheck_ok  = false;

/*===========================================================================*/
/* 镜像预检/落盘(对照 ln_at_cmd_ota.c)                                        */
/*===========================================================================*/
/* 预检 OTA 镜像头：类型合法 + 版本与当前 APP 不同 + 大小不超分区。 */
static int ota_download_precheck(uint32_t app_offset, image_hdr_t *ota_hdr)
{
    image_hdr_t *app_hdr = OS_Malloc(sizeof(image_hdr_t));
    int ret = LN_FALSE;

    if (app_hdr == NULL) {
        LOG(LOG_LVL_ERROR, "[ota] malloc app hdr failed\r\n");
        return LN_FALSE;
    }

    if (OTA_ERR_NONE != image_header_fast_read(app_offset, app_hdr)) {
        LOG(LOG_LVL_ERROR, "[ota] read app header failed\r\n");
        goto exit;
    }

    if ((ota_hdr->image_type != IMAGE_TYPE_ORIGINAL) &&
        (ota_hdr->image_type != IMAGE_TYPE_ORIGINAL_XZ)) {
        LOG(LOG_LVL_ERROR, "[ota] image type %u not support\r\n", (unsigned)ota_hdr->image_type);
        goto exit;
    }

    /* 版本相同不升级(防止刷回同版本)。 */
    if ((((ota_hdr->ver.ver_major << 8) + ota_hdr->ver.ver_minor) ==
         ((app_hdr->ver.ver_major << 8) + app_hdr->ver.ver_minor))) {
        LOG(LOG_LVL_ERROR, "[ota] same version, do not upgrade\r\n");
        goto exit;
    }

    if (((uint32_t)(ota_hdr->img_size_orig + sizeof(image_hdr_t)) > APP_SPACE_SIZE) ||
        ((uint32_t)(ota_hdr->img_size_orig_xz + sizeof(image_hdr_t)) > OTA_SPACE_SIZE)) {
        LOG(LOG_LVL_ERROR, "[ota] size check failed\r\n");
        goto exit;
    }

    ret = LN_TRUE;

exit:
    OS_Free(app_hdr);
    return ret;
}

static int ota_persistent_start(void)
{
    if (s_4k_buf == NULL) {
        s_4k_buf = OS_Malloc(OTA_SECTOR_SIZE);
        if (s_4k_buf == NULL) {
            LOG(LOG_LVL_ERROR, "[ota] alloc 4K buf failed\r\n");
            return LN_FALSE;
        }
        memset(s_4k_buf, 0, OTA_SECTOR_SIZE);
    }

    s_4k_offset    = 0;
    s_flash_offset = 0;
    s_ready_verify = false;
    return LN_TRUE;
}

/* 流式落盘：攒满 4K 擦写一个扇区；首个扇区先做镜像头预检。 */
static int ota_persistent_write(const char *buf, int32_t buf_len)
{
    int part_len = 0;

    if (s_4k_offset + buf_len < OTA_SECTOR_SIZE) {
        memcpy(s_4k_buf + s_4k_offset, buf, buf_len);
        s_4k_offset += buf_len;
    } else {
        part_len = s_4k_offset + buf_len - OTA_SECTOR_SIZE;
        memcpy(s_4k_buf + s_4k_offset, buf, buf_len - part_len);
        s_4k_offset += buf_len - part_len;
    }

    if (s_4k_offset >= (int)OTA_SECTOR_SIZE) {
        if (s_flash_offset == 0) {
            if (LN_TRUE != ota_download_precheck(APP_SPACE_OFFSET, (image_hdr_t *)s_4k_buf)) {
                s_precheck_ok = false;
                return LN_FALSE;
            }
            s_precheck_ok = true;
        }

        LOG(LOG_LVL_INFO, "[ota] write flash 0x%08x\r\n",
            (unsigned)(OTA_SPACE_OFFSET + s_flash_offset));
        hal_flash_erase(OTA_SPACE_OFFSET + s_flash_offset, OTA_SECTOR_SIZE);
        hal_flash_program(OTA_SPACE_OFFSET + s_flash_offset, OTA_SECTOR_SIZE, (uint8_t *)s_4k_buf);

        s_flash_offset += OTA_SECTOR_SIZE;
        memset(s_4k_buf, 0, OTA_SECTOR_SIZE);
        s_4k_offset = 0;
    }

    if (part_len > 0) {
        memcpy(s_4k_buf + s_4k_offset, buf + (buf_len - part_len), part_len);
        s_4k_offset += part_len;
    }

    return LN_TRUE;
}

/* 尾块落盘(不足 4K 仍按整扇区写)。 */
static int ota_persistent_finish(void)
{
    hal_flash_erase(OTA_SPACE_OFFSET + s_flash_offset, OTA_SECTOR_SIZE);
    hal_flash_program(OTA_SPACE_OFFSET + s_flash_offset, OTA_SECTOR_SIZE, (uint8_t *)s_4k_buf);

    OS_Free(s_4k_buf);
    s_4k_buf    = NULL;
    s_4k_offset = 0;

    s_ready_verify = true;
    return LN_TRUE;
}

/* httpsclient 流式回调：下载数据逐块落盘。 */
static int http_get_callback(const char *recvbuf, int32_t recvbuf_len,
                             int32_t total_bytes, int8_t is_recv_finished)
{
    if (!is_recv_finished) {
        if (LN_TRUE != ota_persistent_write(recvbuf, recvbuf_len)) {
            return -1;   /* 预检失败等：中止下载 */
        }
    } else {
        ota_persistent_finish();
        LOG(LOG_LVL_INFO, "[ota] recv %d finished\r\n", (int)total_bytes);
    }
    return recvbuf_len;
}

/* 校验 OTA 分区镜像：头 CRC + 整包 CRC32。 */
static int ota_verify_download(void)
{
    image_hdr_t ota_header;

    if (OTA_ERR_NONE != image_header_fast_read(OTA_SPACE_OFFSET, &ota_header)) {
        LOG(LOG_LVL_ERROR, "[ota] read ota header failed\r\n");
        return LN_FALSE;
    }
    if (OTA_ERR_NONE != image_header_verify(&ota_header)) {
        LOG(LOG_LVL_ERROR, "[ota] verify ota header failed\r\n");
        return LN_FALSE;
    }
    if (OTA_ERR_NONE != image_body_verify(OTA_SPACE_OFFSET, &ota_header)) {
        LOG(LOG_LVL_ERROR, "[ota] verify ota body failed\r\n");
        return LN_FALSE;
    }

    LOG(LOG_LVL_INFO, "[ota] verify ok (ver %u.%u)\r\n",
        (unsigned)ota_header.ver.ver_major, (unsigned)ota_header.ver.ver_minor);
    return LN_TRUE;
}

/*===========================================================================*/
/* 下载任务                                                                   */
/*===========================================================================*/
static void ota_task_entry(void *arg)
{
    HTTP_INFO *http_info = NULL;
    int32_t recv_total = 0;
    uint8_t retry = 0;

    LN_UNUSED(arg);

    while (!netdev_got_ip()) {
        OS_MsDelay(500);
    }

    /* ota_agent 端口初始化(镜像读写走 flash 回调，必须先于首次校验)。 */
    if (OTA_ERR_NONE != ota_port_init()) {
        LOG(LOG_LVL_ERROR, "[ota] port init failed\r\n");
        goto exit_fail;
    }

    LOG(LOG_LVL_WARN, "[ota] download start: %s\r\n", g_ota_url);

    while (retry < SOCK_OTA_RETRY_MAX) {
        retry++;

        if (NULL == (http_info = httpinfo_new())) {
            LOG(LOG_LVL_ERROR, "[ota] httpinfo_new failed\r\n");
        } else if (0 != http_init(&http_info, FALSE)) {
            LOG(LOG_LVL_ERROR, "[ota] http init failed\r\n");
        } else {
            recv_total = 0;
            if (LN_TRUE == ota_persistent_start()) {
                recv_total = http_get_with_callback(http_info, g_ota_url, http_get_callback);
            }
        }

        if (http_info != NULL) {
            http_close(http_info);
            httpinfo_delete(http_info);
            http_info = NULL;
        }

        if (recv_total > 0) {
            LOG(LOG_LVL_INFO, "[ota] total received %d bytes\r\n", (int)recv_total);
            break;
        }

        if (s_precheck_ok != LN_TRUE) {
            /* 镜像头预检失败(版本/大小)：重试无意义。 */
            LOG(LOG_LVL_ERROR, "[ota] precheck failed, abort\r\n");
            break;
        }

        LOG(LOG_LVL_WARN, "[ota] download failed, retry %u/%u\r\n",
            (unsigned)retry, (unsigned)SOCK_OTA_RETRY_MAX);
        OS_SecDelay(5);
    }

    if ((s_precheck_ok == LN_TRUE) && (s_ready_verify == LN_TRUE) &&
        (LN_TRUE == ota_verify_download())) {
        LOG(LOG_LVL_WARN, "[ota] download ok, reboot to apply\r\n");
        ln_nvds_set_ota_upg_state(UPG_STATE_DOWNLOAD_OK);
        OS_MsDelay(100);   /* 等日志冲刷 */
        ln_chip_reboot();  /* 不返回 */
    }

exit_fail:
    LOG(LOG_LVL_ERROR, "[ota] give up\r\n");
    s_started = false;
    OS_ThreadDelete(NULL);
}

/*===========================================================================*/
/* 对外接口                                                                   */
/*===========================================================================*/
int socket_ota_start(const char *url)
{
    size_t len;

    if (s_started) {
        LOG(LOG_LVL_WARN, "[ota] already running\r\n");
        return -1;
    }
    if ((url == NULL) || (strncmp(url, "http", 4) != 0)) {
        LOG(LOG_LVL_ERROR, "[ota] invalid url: %s\r\n", url ? url : "NULL");
        return -1;
    }
    len = strlen(url);
    if ((len == 0) || (len >= sizeof(g_ota_url))) {
        LOG(LOG_LVL_ERROR, "[ota] url too long (%u)\r\n", (unsigned)len);
        return -1;
    }
    memcpy(g_ota_url, url, len + 1);

    s_started = true;
    if (OS_OK != OS_ThreadCreate(&g_ota_thread, "socket_ota", ota_task_entry, NULL,
                                 OS_PRIORITY_NORMAL, SOCK_OTA_TASK_STACK)) {
        s_started = false;
        LOG(LOG_LVL_ERROR, "[ota] task create failed\r\n");
        return -1;
    }
    return 0;
}

bool socket_ota_busy(void)
{
    return s_started;
}

#else /* !SOCK_OTA_EN */

int socket_ota_start(const char *url)
{
    (void)url;
    return -1;
}

bool socket_ota_busy(void)
{
    return false;
}

#endif /* SOCK_OTA_EN */

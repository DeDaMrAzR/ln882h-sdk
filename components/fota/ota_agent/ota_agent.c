#include "ota_agent.h"
#include "ota_image.h"
#include "ota_port.h"
#include "xz_decompress.h"
#include "flash_partition_mgr.h"
#include <string.h>
#include "ln882h.h"
#include "ln_utils.h"
#include "reg_cache.h"

static uint8_t temp_buf[LEN_4KB];

static image_hdr_t         app_header;
static image_hdr_t         ota_header;
static partition_info_t    partition_info_app;
static partition_info_t    partition_info_ota;
static uint32_t            xz_already_read = 0;

static int verify_total_img_partition(partition_type_t type, \
                                      partition_info_t *info, image_hdr_t *hdr)
{
    int err;

    if (LN_TRUE != ln_fetch_partition_info(type, info)) {
        return OTA_ERR_PARTITION_TAB;
    }

    if (OTA_ERR_NONE != (err = image_header_read(type, hdr))) {
        return err;
    }

    if (OTA_ERR_NONE != (err = image_header_verify(hdr))) {
        return err;
    }

    if (OTA_ERR_NONE != (err = image_body_verify(info->start_addr, hdr))) {
        return err;
    }

    return OTA_ERR_NONE;
}

static int orig_image_do_restore(uint32_t app_body_offset, \
                                 uint32_t ota_body_offset, uint32_t size)
{
    uint32_t i = 0;
    uint32_t count_4k = size / LEN_4KB;
    uint32_t remainder_4k = size % LEN_4KB;
    ota_port_ctx_t * port = ota_get_port_ctx();

    for (i = 0; i < count_4k; i++) {
        port->flash_drv.read(ota_body_offset, temp_buf, LEN_4KB);
        port->flash_drv.write(app_body_offset, temp_buf, LEN_4KB);
        ota_body_offset += LEN_4KB;
        app_body_offset += LEN_4KB;
    }

    if (remainder_4k) {
        port->flash_drv.read(ota_body_offset, temp_buf, remainder_4k);
        port->flash_drv.write(app_body_offset, temp_buf, remainder_4k);
    }

    return OTA_ERR_NONE;
}

static int decompress_read_cb(uint8_t **buf, uint32_t *buf_len)
{
	int32_t tmp_len;
    uint32_t ota_xz_size = ota_header.img_size_orig_xz;
    uint32_t ota_img_body_offset = partition_info_ota.start_addr + sizeof(image_hdr_t);
    ota_port_ctx_t * port = ota_get_port_ctx();

	tmp_len = ota_xz_size - xz_already_read;
	if (tmp_len > LEN_4KB) {
		tmp_len = LEN_4KB;
	}

	*buf = temp_buf;

    port->flash_drv.read(ota_img_body_offset + xz_already_read, *buf, tmp_len);

	*buf_len = tmp_len;
	xz_already_read += tmp_len;

	return XZ_RET_OK;
}

static int decompress_write_cb(uint32_t offset, uint8_t *buf, uint32_t buf_len)
{
    LN_UNUSED(offset);

    uint32_t app_img_body_offset = partition_info_app.start_addr + sizeof(image_hdr_t);
    ota_port_ctx_t * port = ota_get_port_ctx();
    static uint32_t xz_already_write = 0;

    port->flash_drv.write(app_img_body_offset + xz_already_write, buf, buf_len);

	xz_already_write += buf_len;

	return XZ_RET_OK;
}

static int xz_image_do_restore(uint32_t ota_body_offset, uint32_t size)
{
	LN_UNUSED(size);

	write_cb_t out;
	read_cb_t in;
    xz_header_t xz_header = {0,};
    ota_port_ctx_t * port = ota_get_port_ctx();

	out.Write = decompress_write_cb;
	in.Read   = decompress_read_cb;

    port->flash_drv.read(ota_body_offset, &xz_header, sizeof(xz_header_t));

    xz_already_read += sizeof(xz_header_t);

    if (XZ_RET_OK != xz_decompress_buf_to_buf(xz_header.header, &out, &in)) {
        return OTA_ERR_DECOMPRESS;
    }

    return OTA_ERR_NONE;
}

static int restore_image(jump_to_app_t jump_to_app)
{
    static image_hdr_t  img_hdr_temp;
    upg_state_t  upgrade_state;
    uint32_t app_body_offset = 0;
    uint32_t ota_body_offset = 0;
    uint32_t size = 0;
    ota_port_ctx_t * port = ota_get_port_ctx();
    int err = OTA_ERR_NONE;

    switch(ota_header.image_type)
    {
        case IMAGE_TYPE_ORIGINAL:
            // copy header
            port->flash_drv.write(partition_info_app.start_addr, &ota_header, sizeof(image_hdr_t));

            // copy image
            app_body_offset = partition_info_app.start_addr + sizeof(image_hdr_t);
            ota_body_offset = partition_info_ota.start_addr + sizeof(image_hdr_t);
            size = ota_header.img_size_orig;
            if (OTA_ERR_NONE != (err = orig_image_do_restore(app_body_offset, \
                                                             ota_body_offset, size))) {
                return err;
            }

            // verify app partition(new image)
            if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_APP, \
                                                                &partition_info_app, &app_header))) {
                //TODO:HOOK
                return err;
            }

            // update OTA upg state
            upgrade_state = UPG_STATE_RESTORE_OK;

            if (LN_TRUE != port->upg_state_set(upgrade_state)) {
                //TODO:HOOK
                return OTA_ERR_NVDS_RW;
            }

            jump_to_app(0, partition_info_app.start_addr + sizeof(image_hdr_t));
            return OTA_ERR_NONE;

        case IMAGE_TYPE_ORIGINAL_XZ:
            // copy header
            memcpy(&img_hdr_temp, &ota_header, sizeof(image_hdr_t));
            img_hdr_temp.image_type = IMAGE_TYPE_ORIGINAL;
            img_hdr_temp.header_crc32 = ln_crc32_signle_cal((uint8_t *)&img_hdr_temp, \
                                                     sizeof(image_hdr_t) - sizeof(uint32_t));

            port->flash_drv.write(partition_info_app.start_addr, &img_hdr_temp, sizeof(image_hdr_t));

            // copy image
            ota_body_offset = partition_info_ota.start_addr + sizeof(image_hdr_t);
            size = ota_header.img_size_orig_xz;

            // it takes a lot of time.
            if (OTA_ERR_NONE != (err = xz_image_do_restore(ota_body_offset, size))) {
                return err;
            }

            // verify app partition(new image)
            if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_APP, \
                                                             &partition_info_app, &app_header))) {
                //TODO:HOOK
                return err;
            }

            // update OTA upg state
            upgrade_state = UPG_STATE_RESTORE_OK;

            if (LN_TRUE != port->upg_state_set(upgrade_state)) {
                //TODO:HOOK
                return OTA_ERR_NVDS_RW;
            }

            jump_to_app(0, partition_info_app.start_addr + sizeof(image_hdr_t));
            return OTA_ERR_NONE;

        case IMAGE_TYPE_DIFF:
        case IMAGE_TYPE_DIFF_XZ:
            if ((app_header.ver.ver_major == ota_header.ver_diff_depend.ver_major) && \
                (app_header.ver.ver_minor == ota_header.ver_diff_depend.ver_minor))
            {
                // this feature is not supported yet.
                return OTA_ERR_NOT_SUPPORT;
            }
            /* why? it's impossible to go into this branch */
            else
            {
                // download ok! why? App should check it!
                return OTA_ERR_IMPOSSIBLE_VER;
            }

        default:
            return OTA_ERR_IMG_TYPE;
    }
}

/***********************************************************************************
 * A/B slot(APP + APP2) OTA.
 *
 * Layout: both slots hold a complete firmware(image_hdr_t + body), the image is
 * ALWAYS linked at (CACHE_FLASH_BASE + APP.start + IMAGE_HEADER_SIZE). Running
 * from APP2 only shifts the XIP cache window, so the same binary works in both
 * slots.
 *
 * NVDS handshake fields:
 *   NV1  OTA_UPG_STATE : UPG_STATE_AB_REQ_TRY / AB_TRYING / AB_NORMAL / AB_ROLLBACK_REQ
 *   NV14 OTA_AB_INFO   : {active_slot, try_slot, try_cnt, flags}, updated by ONE
 *                        single write, committed atomically by the NVDS ping-pong
 *                        sectors.
 *
 * State machine(2nd boot side, idempotent for every intermediate power loss):
 *
 *   AB_REQ_TRY  : app downloaded&verified a new image into try_slot.
 *                 boot verifies it(full crc on first try) -> {active=try, cnt+1}
 *                 -> AB_TRYING -> jump it.
 *                 verify fail -> discard try -> AB_NORMAL -> jump active(old image
 *                 is never erased, it is always bootable).
 *   AB_TRYING   : the unconfirmed image is running.
 *                 cnt >= OTA_AB_MAX_BOOT_RETRY(image crashed repeatedly and never
 *                 confirmed) -> auto rollback to the other slot, but ONLY if the
 *                 app has enabled it(NV14 flag OTA_AB_FLAG_AUTO_RB_DIS cleared).
 *                 it is DISABLED by default: rapid power-cycles of an unstable
 *                 customer supply also count boots and are not a firmware fault.
 *                 else -> {cnt+1, saturated at 0xFF} -> jump it again.
 *   AB_ROLLBACK_REQ : app detected anomaly and requested rollback.
 *                 boot verifies the other slot -> {active=other} -> AB_NORMAL ->
 *                 jump it. invalid image -> stay on the current slot.
 *   others      : normal boot, active slot. if the active image header is damaged
 *                 and the other slot verifies OK, boot the other slot(self-heal).
 ***********************************************************************************/

static partition_info_t    ab_slot_info[2];

static uint8_t ab_other_slot(uint8_t slot)
{
    return (OTA_AB_SLOT_APP == slot) ? OTA_AB_SLOT_APP2 : OTA_AB_SLOT_APP;
}

static partition_type_t ab_slot_type(uint8_t slot)
{
    return (OTA_AB_SLOT_APP == slot) ? PARTITION_TYPE_APP : PARTITION_TYPE_APP2;
}

static int ab_ctrl_write(const ota_port_ctx_t * port, uint8_t active, uint8_t try_slot, uint8_t cnt, uint8_t flags)
{
    ota_ab_ctrl_u ctrl;

    ctrl.ctrl.active_slot = active;
    ctrl.ctrl.try_slot    = try_slot;
    ctrl.ctrl.try_cnt     = cnt;
    ctrl.ctrl.flags       = flags;

    if (LN_TRUE != port->ab_info_set(ctrl.value)) {
        return OTA_ERR_NVDS_RW;
    }
    return OTA_ERR_NONE;
}

static int ab_state_write(const ota_port_ctx_t * port, upg_state_t state)
{
    if (LN_TRUE != port->upg_state_set(state)) {
        return OTA_ERR_NVDS_RW;
    }
    return OTA_ERR_NONE;
}

/**
 * @brief jump to the image of "slot".
 * @note  cache_base shifts the XIP window so that the image keeps running at its
 *        link address(CACHE_FLASH_BASE + APP.start + IMAGE_HEADER_SIZE).
 */
static int ab_boot_slot(jump_to_app_t jump_to_app, uint8_t slot)
{
    uint32_t cache_base = 0;

    if (OTA_AB_SLOT_APP2 == slot) {
        cache_base = ab_slot_info[OTA_AB_SLOT_APP2].start_addr - ab_slot_info[OTA_AB_SLOT_APP].start_addr;
    }

    jump_to_app(cache_base, ab_slot_info[OTA_AB_SLOT_APP].start_addr + sizeof(image_hdr_t));
    return OTA_ERR_NONE;
}

static int ab_verify_slot_full(uint8_t slot, image_hdr_t *hdr)
{
    int err;
    partition_info_t info;

    if (OTA_ERR_NONE != (err = image_header_fast_read(ab_slot_info[slot].start_addr, hdr))) {
        return err;
    }
    if (OTA_ERR_NONE != (err = image_header_verify(hdr))) {
        return err;
    }
    info = ab_slot_info[slot];
    if (OTA_ERR_NONE != (err = image_body_verify(info.start_addr, hdr))) {
        return err;
    }
    return OTA_ERR_NONE;
}

static int ota_ab_boot_agent(jump_to_app_t jump_to_app)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;
    upg_state_t      state = (upg_state_t)((uint32_t)-1);
    image_hdr_t      hdr;

    ctrl.value = 0xFFFFFFFF;

    if (LN_TRUE != ln_fetch_partition_info(PARTITION_TYPE_APP,  &ab_slot_info[OTA_AB_SLOT_APP])) {
        return OTA_ERR_PARTITION_TAB;
    }
    if (LN_TRUE != ln_fetch_partition_info(PARTITION_TYPE_APP2, &ab_slot_info[OTA_AB_SLOT_APP2])) {
        return OTA_ERR_PARTITION_TAB;
    }

    if (LN_TRUE != port->upg_state_get(&state)) {
        state = (upg_state_t)((uint32_t)-1);
    }
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        ctrl.value = 0xFFFFFFFF;
    }

    /* normalize garbage(erased flash reads 0xFF) */
    if (ctrl.ctrl.active_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.active_slot = OTA_AB_SLOT_APP;
    }
    if (ctrl.ctrl.try_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.try_slot = OTA_AB_SLOT_NONE;
    }

    switch ((uint32_t)state)
    {
        case UPG_STATE_AB_REQ_TRY:
        case UPG_STATE_AB_TRYING:
        {
            uint8_t target  = ctrl.ctrl.try_slot;
            uint8_t new_cnt = (ctrl.ctrl.try_cnt < 0xFFu) ? (uint8_t)(ctrl.ctrl.try_cnt + 1u) : 0xFFu;
            int     err;

            if (OTA_AB_SLOT_NONE == target) {
                /* nothing to try, back to normal */
                ab_ctrl_write(port, ctrl.ctrl.active_slot, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
                ab_state_write(port, UPG_STATE_AB_NORMAL);
                return ab_boot_slot(jump_to_app, ctrl.ctrl.active_slot);
            }

            if ((UPG_STATE_AB_TRYING == state) && (ctrl.ctrl.try_cnt >= OTA_AB_MAX_BOOT_RETRY) && \
                (0 == (ctrl.ctrl.flags & OTA_AB_FLAG_AUTO_RB_DIS))) {
                /* the unconfirmed image has failed to confirm for too many boots:
                   it crashes/hangs before the app can confirm or request rollback.
                   fall back to the other slot automatically.
                   NOTE: only when the app has enabled this feature. it is DISABLED
                   by default: rapid power-cycles of an unstable customer supply
                   also count boots and are not a firmware fault. */
                uint8_t back = ab_other_slot(ctrl.ctrl.active_slot);

                if (OTA_ERR_NONE == ab_verify_slot_full(back, &hdr)) {
                    ab_ctrl_write(port, back, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
                    ab_state_write(port, UPG_STATE_AB_NORMAL);
                    return ab_boot_slot(jump_to_app, back);
                }
                /* rollback image is broken too, stay on the current slot. */
                ab_ctrl_write(port, ctrl.ctrl.active_slot, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
                ab_state_write(port, UPG_STATE_AB_NORMAL);
                return ab_boot_slot(jump_to_app, ctrl.ctrl.active_slot);
            }

            /* verify the target image: full body crc on the first try, header only
               on retries(the body was verified before the first jump and flash
               content does not change by itself). */
            err = image_header_fast_read(ab_slot_info[target].start_addr, &hdr);
            if (OTA_ERR_NONE == err) {
                err = image_header_verify(&hdr);
            }
            if ((OTA_ERR_NONE == err) && (0 == ctrl.ctrl.try_cnt)) {
                err = image_body_verify(ab_slot_info[target].start_addr, &hdr);
            }
            if (OTA_ERR_NONE != err) {
                /* target image broken -> discard this try, the old image in the
                   active slot is untouched, just keep running it. */
                ab_ctrl_write(port, ctrl.ctrl.active_slot, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
                ab_state_write(port, UPG_STATE_AB_NORMAL);
                return ab_boot_slot(jump_to_app, ctrl.ctrl.active_slot);
            }

            /* commit: the target slot becomes the active(unconfirmed) one.
               NOTE: NV14 is written BEFORE NV1, if power is lost in between, the
               next boot re-enters this branch and reaches the same decision. */
            ab_ctrl_write(port, target, target, new_cnt, ctrl.ctrl.flags);
            ab_state_write(port, UPG_STATE_AB_TRYING);
            return ab_boot_slot(jump_to_app, target);
        }

        case UPG_STATE_AB_ROLLBACK_REQ:
        {
            uint8_t back = ab_other_slot(ctrl.ctrl.active_slot);

            if (OTA_ERR_NONE == ab_verify_slot_full(back, &hdr)) {
                ab_ctrl_write(port, back, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
                ab_state_write(port, UPG_STATE_AB_NORMAL);
                return ab_boot_slot(jump_to_app, back);
            }
            /* the rollback target is broken, stay on the current slot. */
            ab_ctrl_write(port, ctrl.ctrl.active_slot, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
            ab_state_write(port, UPG_STATE_AB_NORMAL);
            return ab_boot_slot(jump_to_app, ctrl.ctrl.active_slot);
        }

        default:
        {
            /* AB_NORMAL / first startup(erased NVDS) / legacy garbage value:
               normal boot from the active slot. */
            uint8_t run = ctrl.ctrl.active_slot;

            /* cheap health check on the active image header, self-heal to the
               other slot if this one is damaged and the other one verifies OK. */
            if ((OTA_ERR_NONE != image_header_fast_read(ab_slot_info[run].start_addr, &hdr)) || \
                (OTA_ERR_NONE != image_header_verify(&hdr)))
            {
                uint8_t other = ab_other_slot(run);

                if (OTA_ERR_NONE == ab_verify_slot_full(other, &hdr)) {
                    ab_ctrl_write(port, other, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags);
                    run = other;
                }
            }

            return ab_boot_slot(jump_to_app, run);
        }
    }
}

/* --------------------- A/B slot OTA APIs (app side) --------------------- */

int ota_ab_is_supported(void)
{
    partition_info_t info;

    if (LN_TRUE == ln_fetch_partition_info(PARTITION_TYPE_APP2, &info)) {
        return LN_TRUE;
    }
    return LN_FALSE;
}

uint8_t ota_ab_running_slot(void)
{
    /* the XIP cache base is configured by 2nd boot right before the jump, it is
       the ground truth of which slot the running firmware comes from. */
    return (0 == cache_flash_base_addr_getf()) ? OTA_AB_SLOT_APP : OTA_AB_SLOT_APP2;
}

int ota_ab_get_status(ota_ab_status_t *status)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;

    if (NULL == status) {
        return OTA_ERR_INVALID_PARAM;
    }

    ctrl.value = 0xFFFFFFFF;
    status->state = (uint32_t)-1;

    if (LN_TRUE != port->upg_state_get((upg_state_t *)&status->state)) {
        status->state = (uint32_t)-1;
    }
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        ctrl.value = 0xFFFFFFFF;
    }
    if (ctrl.ctrl.active_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.active_slot = OTA_AB_SLOT_APP;
    }
    if (ctrl.ctrl.try_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.try_slot = OTA_AB_SLOT_NONE;
    }

    status->active_slot  = ctrl.ctrl.active_slot;
    status->try_slot     = ctrl.ctrl.try_slot;
    status->try_cnt      = ctrl.ctrl.try_cnt;
    status->running_slot = ota_ab_running_slot();
    return OTA_ERR_NONE;
}

int ota_ab_request_try(uint8_t target_slot)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;

    if (LN_TRUE != ota_ab_is_supported()) {
        return OTA_ERR_PARTITION_TAB;
    }
    if (target_slot > OTA_AB_SLOT_APP2) {
        return OTA_ERR_INVALID_PARAM;
    }

    ctrl.value = 0xFFFFFFFF;
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        ctrl.value = 0xFFFFFFFF;
    }
    if (ctrl.ctrl.active_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.active_slot = OTA_AB_SLOT_APP;
    }
    if (target_slot == ctrl.ctrl.active_slot) {
        /* the new image must land in the inactive slot */
        return OTA_ERR_INVALID_PARAM;
    }

    /* NV14 first(committed atomically), NV1 last: NV1 is the trigger watched
       by 2nd boot. if power is lost between the two writes, the request simply
       does not take effect and the device keeps running the current image. */
    if (OTA_ERR_NONE != ab_ctrl_write(port, ctrl.ctrl.active_slot, target_slot, 0, ctrl.ctrl.flags)) {
        return OTA_ERR_NVDS_RW;
    }
    return ab_state_write(port, UPG_STATE_AB_REQ_TRY);
}

int ota_ab_confirm(void)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;
    upg_state_t      state = (upg_state_t)((uint32_t)-1);

    ctrl.value = 0xFFFFFFFF;
    if (LN_TRUE != port->upg_state_get(&state)) {
        return OTA_ERR_UPG_STATE;
    }
    if (UPG_STATE_AB_TRYING != state) {
        return OTA_ERR_UPG_STATE;
    }

    ctrl.value = 0xFFFFFFFF;
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        return OTA_ERR_NVDS_RW;
    }
    if (ctrl.ctrl.active_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.active_slot = OTA_AB_SLOT_APP;
    }

    /* clear the try info, the running image becomes the confirmed one. */
    if (OTA_ERR_NONE != ab_ctrl_write(port, ctrl.ctrl.active_slot, OTA_AB_SLOT_NONE, 0, ctrl.ctrl.flags)) {
        return OTA_ERR_NVDS_RW;
    }
    return ab_state_write(port, UPG_STATE_AB_NORMAL);
}

int ota_ab_rollback(void)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;
    image_hdr_t      hdr;
    partition_info_t info;
    uint8_t          back;

    if (LN_TRUE != ota_ab_is_supported()) {
        return OTA_ERR_PARTITION_TAB;
    }

    ctrl.value = 0xFFFFFFFF;
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        ctrl.value = 0xFFFFFFFF;
    }
    if (ctrl.ctrl.active_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.active_slot = OTA_AB_SLOT_APP;
    }

    back = ab_other_slot(ctrl.ctrl.active_slot);

    /* early sanity check of the rollback target, 2nd boot re-verifies(full crc)
       before actually jumping. */
    if (LN_TRUE != ln_fetch_partition_info(ab_slot_type(back), &info)) {
        return OTA_ERR_PARTITION_TAB;
    }
    if ((OTA_ERR_NONE != image_header_fast_read(info.start_addr, &hdr)) || \
        (OTA_ERR_NONE != image_header_verify(&hdr)))
    {
        return OTA_ERR_IMG_HEADER_VERIFY;
    }

    return ab_state_write(port, UPG_STATE_AB_ROLLBACK_REQ);
}

int ota_ab_auto_rollback_enable(uint8_t enable)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;

    if (LN_TRUE != ota_ab_is_supported()) {
        return OTA_ERR_PARTITION_TAB;
    }

    ctrl.value = 0xFFFFFFFF;
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        return OTA_ERR_NVDS_RW;
    }
    if (ctrl.ctrl.active_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.active_slot = OTA_AB_SLOT_APP;
    }
    if (ctrl.ctrl.try_slot > OTA_AB_SLOT_APP2) {
        ctrl.ctrl.try_slot = OTA_AB_SLOT_NONE;
    }

    if (enable) {
        ctrl.ctrl.flags &= (uint8_t)(~OTA_AB_FLAG_AUTO_RB_DIS);
    } else {
        ctrl.ctrl.flags |= OTA_AB_FLAG_AUTO_RB_DIS;
    }

    /* flags is part of the atomic 4-byte NV14 write, active/try/cnt keep untouched */
    return ab_ctrl_write(port, ctrl.ctrl.active_slot, ctrl.ctrl.try_slot, ctrl.ctrl.try_cnt,
                         ctrl.ctrl.flags);
}

int ota_ab_auto_rollback_is_enabled(void)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    ota_ab_ctrl_u    ctrl;

    ctrl.value = 0xFFFFFFFF;
    if (LN_TRUE != port->ab_info_get(&ctrl.value)) {
        /* erased NVDS: flag bits read 1 -> the feature is disabled by default */
        return LN_FALSE;
    }
    return (0 == (ctrl.ctrl.flags & OTA_AB_FLAG_AUTO_RB_DIS)) ? LN_TRUE : LN_FALSE;
}

/***********************************************************************************
 * boot entry: dispatch by the flash partition layout.
 *   - APP2 partition exists -> A/B slot OTA(see ota_ab_boot_agent).
 *   - OTA  partition exists -> legacy single-slot OTA(restore into APP).
 ***********************************************************************************/
int ota_boot_upgrade_agent(jump_to_app_t jump_to_app)
{
    ota_port_ctx_t * port = ota_get_port_ctx();
    upg_state_t  upgrade_state = (upg_state_t)((uint32_t)-1);
    int err = OTA_ERR_NONE;
    int ret = 0;

    if (LN_TRUE != ln_fetch_partition_info(PARTITION_TYPE_APP, &partition_info_app)) {
        return OTA_ERR_PARTITION_TAB;
    }

    if (LN_TRUE == ln_fetch_partition_info(PARTITION_TYPE_APP2, &ab_slot_info[OTA_AB_SLOT_APP2])) {
        return ota_ab_boot_agent(jump_to_app);
    }

    ret = port->upg_state_get(&upgrade_state);
    if ((ret != LN_TRUE) || (upgrade_state == (upg_state_t)((uint32_t)-1)))
    {
        /* upg state parameter stored in the NVDS, if we have never set upgrade_state, 
           its original value is 0xFFFFFFFF((uint32_t)-1).  
           if reach here, may be first startup or NVDS damaged */

        /**
         * This part of the code is reserved for debug
        */
        // debug code start
        // LOG("upgrade_state = 0x%x", upgrade_state);
        // if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_APP, \
        //                                               &partition_info_app, &app_header))) {
        //     //TODO:HOOK
        //     return err;
        // }
        // debug code end

        jump_to_app(0, partition_info_app.start_addr + sizeof(image_hdr_t));
        return OTA_ERR_NONE;
    }

    if (UPG_STATE_DOWNLOAD_OK != upgrade_state)
    {
        /**
         * This part of the code is reserved for debug
        */
       // debug code start
        // if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_APP, \
        //                                               &partition_info_app, &app_header))) {
        //     //TODO:HOOK
        //     return err;
        // }
        // debug code end

        jump_to_app(0, partition_info_app.start_addr + sizeof(image_hdr_t));
        return OTA_ERR_NONE;
    }
    else
    {
        if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_APP, \
                                                      &partition_info_app, &app_header)))
        {
            /* a power loss may have occurred during the last copy. */
            if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_OTA, \
                                                          &partition_info_ota, &ota_header))) {
                //abnormal!!! app&ota image are damaged!
                //TODO:HOOK
                return err;
            }

            port->flash_drv.erase(partition_info_app.start_addr, partition_info_app.size);
            return restore_image(jump_to_app);
        }
        else
        {
            if (OTA_ERR_NONE != (err = verify_total_img_partition(PARTITION_TYPE_OTA, \
                                                          &partition_info_ota, &ota_header))) {
                //update OTA upg state [upg restory filed]

                //jump to app!
                jump_to_app(0, partition_info_app.start_addr + sizeof(image_hdr_t));

                return err;//ota image err but wo also jump to app
            }

            // version compare
            // 如果 APP 分区和 OTA 分区版本不一样，则升级
            // 如果 APP 分区和 OTA 分区版本一样：
            //   1. OTA 分区下载的固件是同一个固件，不升级。
            //   2. OTA 状态未更新的时候发生掉电，此时 ota img hdr 已经拷贝到 app 分区，这个时候需要校验 img crc
            //      如果 OTA 分区的 img crc 和 app 里面的 img crc 相同，则 ota 固件已经拷贝到 app 分区，只需要更新 ota 状态。
            //      如果 OTA 分区的 img crc 和 app 里面的 img crc 不同，则 ota 固件尚未完整拷贝到 app 分区，需要重新拷贝！！！
            if (((ota_header.ver.ver_major << 8) + ota_header.ver.ver_minor) == \
                ((app_header.ver.ver_major << 8) + app_header.ver.ver_minor))
            {
                /* a power loss may have occurred after the last restore before the UPG STATE update. */
                if ((app_header.img_size_orig == ota_header.img_size_orig) && \
                    (app_header.img_crc32_orig == ota_header.img_crc32_orig))
                {
                    //update OTA param
                    upgrade_state = UPG_STATE_RESTORE_OK;

                    if (LN_TRUE != port->upg_state_set(upgrade_state)) {
                        //TODO:HOOK
                        return OTA_ERR_NVDS_RW;
                    }

                    jump_to_app(0, partition_info_app.start_addr + sizeof(image_hdr_t));
                    return OTA_ERR_NONE;
                }
                /* same version, but new image! Normally this situation should not exist. */
                else
                {
                    port->flash_drv.erase(partition_info_app.start_addr, partition_info_app.size);
                    return restore_image(jump_to_app);
                }
            }
            else
            {
                port->flash_drv.erase(partition_info_app.start_addr, partition_info_app.size);
                return restore_image(jump_to_app);
            }
        }
    }

    return 0;
}

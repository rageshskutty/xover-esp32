/* V2-10b USB config drive (ADR 0039): TinyUSB mass-storage callbacks over the cfgdisk volume.
 * Core 0 only. The callbacks run in the xo_usb task; xousb_drive_poll and xousb_drive_publish run in
 * the app task. They never touch the volume at the same time: the USB side reads and writes it only
 * in DRIVE_READY, the app side only in the other states, and the state moves by atomic stores. */
#include "xousb.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "tusb.h"

#include "cfgdisk.h"

#define TAG "xousb"

#define CFG_NAME     "config.json"
#define CFG_SHORT    "CONFIG~1JSO"
#define README_NAME  "README.TXT"
#define README_SHORT "README  TXT"
#define RESULT_NAME  "RESULT.TXT"
#define RESULT_SHORT "RESULT  TXT"
#define SENSE_ASC_NOT_PRESENT 0x3AU   /* medium not present */
#define SENSE_ASC_CHANGED     0x28U   /* not ready to ready change, medium may have changed */
#define SENSE_ASC_INVALID_CMD 0x20U

typedef enum {
    DRIVE_OFF = 0,  /* nothing published yet, or the app is rewriting the volume */
    DRIVE_READY,    /* the host may read and write */
    DRIVE_EJECTED,  /* the host ejected it; the app has not looked yet */
} drive_state_t;

static const char k_readme[] =
    "xover config drive (V2-10b)\r\n"
    "\r\n"
    "config.json is the configuration the device runs now.\r\n"
    "To change it: copy your file over it (keep the name config.json), then eject this drive\r\n"
    "(Windows: right-click the drive, Eject; macOS: Eject). The device checks the file like a\r\n"
    "network upload, applies it, saves it, and shows the drive again with RESULT.TXT.\r\n"
    "\r\n"
    "The protection block must be identical to the one in the device; protection changes only in\r\n"
    "an admin window. Unplugging the cable without ejecting discards the copy.\r\n";

/* 192 KB volume in PSRAM: core 0 only, never used by the DSP task. */
EXT_RAM_BSS_ATTR static uint8_t s_img[CFGDISK_BYTES];

static atomic_int s_state;            /* drive_state_t */
static atomic_bool s_attention;       /* report a medium change once, after a publish */
static uint32_t s_pub_crc;            /* config.json as published (app task only) */
static size_t s_pub_len;

/* ---- TinyUSB mass-storage callbacks (xo_usb task) ---- */

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4])
{
    (void)lun;
    static const char k_vid[8] = { 'x', 'o', 'v', 'e', 'r', ' ', ' ', ' ' };
    static const char k_pid[16] = { 'C', 'o', 'n', 'f', 'i', 'g', ' ', 'd', 'r', 'i', 'v', 'e', ' ', ' ', ' ', ' ' };
    static const char k_rev[4] = { '1', '.', '0', ' ' };
    memcpy(vendor_id, k_vid, sizeof k_vid);
    memcpy(product_id, k_pid, sizeof k_pid);
    memcpy(product_rev, k_rev, sizeof k_rev);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun)
{
    if (atomic_load(&s_state) != DRIVE_READY) {
        (void)tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, SENSE_ASC_NOT_PRESENT, 0U);
        return false;
    }
    if (atomic_exchange(&s_attention, false)) {
        (void)tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, SENSE_ASC_CHANGED, 0U);
        return false;
    }
    return true;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size)
{
    (void)lun;
    *block_count = CFGDISK_SECTORS;
    *block_size = (uint16_t)CFGDISK_SECTOR;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject)
{
    (void)lun;
    (void)power_condition;
    if (load_eject && !start) {
        int expected = DRIVE_READY;
        (void)atomic_compare_exchange_strong(&s_state, &expected, DRIVE_EJECTED);
    }
    return true;
}

bool tud_msc_prevent_allow_medium_removal_cb(uint8_t lun, uint8_t prohibit_removal, uint8_t control)
{
    (void)lun;
    (void)prohibit_removal;
    (void)control;
    return true;
}

bool tud_msc_is_writable_cb(uint8_t lun)
{
    (void)lun;
    return true;
}

/* Bounds of one transfer inside the volume, NULL if outside it or the drive is not ready. */
static uint8_t *io_ptr(uint8_t lun, uint32_t lba, uint32_t offset, uint32_t bufsize)
{
    if (atomic_load(&s_state) != DRIVE_READY) {
        (void)tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, SENSE_ASC_NOT_PRESENT, 0U);
        return NULL;
    }
    const uint64_t pos = ((uint64_t)lba * CFGDISK_SECTOR) + offset;
    if (pos > CFGDISK_BYTES || bufsize > (CFGDISK_BYTES - pos)) {
        return NULL;
    }
    return &s_img[(size_t)pos];
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize)
{
    const uint8_t *p = io_ptr(lun, lba, offset, bufsize);
    if (p == NULL) {
        return TUD_MSC_RET_ERROR;
    }
    memcpy(buffer, p, bufsize);
    return (int32_t)bufsize;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bufsize)
{
    uint8_t *p = io_ptr(lun, lba, offset, bufsize);
    if (p == NULL) {
        return TUD_MSC_RET_ERROR;
    }
    memcpy(p, buffer, bufsize);
    return (int32_t)bufsize;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer, uint16_t bufsize)
{
    (void)scsi_cmd;
    (void)buffer;
    (void)bufsize;
    (void)tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, SENSE_ASC_INVALID_CMD, 0U);
    return -1;
}

/* ---- app task ---- */

xousb_drive_ev_t xousb_drive_poll(char *out, size_t cap, size_t *len, const char **why)
{
    if (out == NULL || len == NULL || why == NULL || atomic_load(&s_state) != DRIVE_EJECTED) {
        return XOUSB_DRIVE_IDLE;
    }
    atomic_store(&s_state, DRIVE_OFF);
    size_t n = 0U;
    const cfgdisk_err_t e = cfgdisk_read(s_img, sizeof s_img, CFG_NAME, (uint8_t *)out, cap, &n);
    if (e != CFGDISK_OK) {
        *why = cfgdisk_err_str(e);
        return XOUSB_DRIVE_BAD;
    }
    if (n == s_pub_len && esp_rom_crc32_le(0U, (const uint8_t *)out, (uint32_t)n) == s_pub_crc) {
        return XOUSB_DRIVE_SAME;
    }
    *len = n;
    return XOUSB_DRIVE_NEW;
}

esp_err_t xousb_drive_publish(const char *cfg, size_t len, const char *result)
{
    if (atomic_load(&s_state) == DRIVE_READY || (cfg == NULL && len != 0U) || result == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    cfgdisk_file_t f[3] = {
        { README_NAME, README_SHORT, (const uint8_t *)k_readme, sizeof k_readme - 1U },
    };
    size_t n = 1U;
    if (len != 0U) {
        f[n++] = (cfgdisk_file_t){ CFG_NAME, CFG_SHORT, (const uint8_t *)cfg, len };
    }
    if (result[0] != '\0') {
        f[n++] = (cfgdisk_file_t){ RESULT_NAME, RESULT_SHORT, (const uint8_t *)result, strlen(result) };
    }
    const cfgdisk_err_t e = cfgdisk_format(s_img, sizeof s_img, f, n);
    if (e != CFGDISK_OK) {
        ESP_LOGE(TAG, "config drive: format failed (%s)", cfgdisk_err_str(e));
        return ESP_FAIL;
    }
    s_pub_len = len;
    s_pub_crc = (len != 0U) ? esp_rom_crc32_le(0U, (const uint8_t *)cfg, (uint32_t)len) : 0U;
    atomic_store(&s_attention, true);
    atomic_store(&s_state, DRIVE_READY);
    return ESP_OK;
}

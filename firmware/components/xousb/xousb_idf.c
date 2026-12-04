/* V2-10a USB speaker (ADR 0031): TinyUSB device task, UAC1 class requests, sample pull.
 * Core 0 only. Behaviour on hardware: see docs/bringup-log.md (V2-10a). */
#include "xousb.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "esp_private/usb_phy.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tusb.h"

#include "usbpcm.h"
#include "xousb_desc.h"

#define TAG "xousb"

#define USB_TASK_NAME   "xo_usb"
#define USB_TASK_STACK  4096U
#define USB_TASK_PRIO   5U
#define USB_TASK_CORE   0
#define PULL_MAX_FRAMES 64U    /* the audiosrc producer reads at most 64 frames per call */
#define SR_BYTES        3U     /* UAC1 sampling frequency control: 3 bytes */
#define FIFO_LEVEL_BYTES (CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ / 2)
#define FIFO_LEVEL_FRAMES ((size_t)FIFO_LEVEL_BYTES / USBPCM_BYTES_PER_FRAME)
#define FU_CHANNELS     3U     /* master + left + right */
#define DROP_CHUNK_FRAMES PULL_MAX_FRAMES

_Static_assert(FIFO_LEVEL_BYTES % USBPCM_BYTES_PER_FRAME == 0, "FIFO level is whole frames");

static usb_phy_handle_t s_phy;
static bool s_started;
static atomic_bool s_mounted;
static atomic_bool s_streaming;
static atomic_bool s_mute;
static atomic_int_fast16_t s_vol_db256;
static atomic_uint_fast32_t s_vol_gen;     /* bumped by a host change; the pull applies it */
static atomic_uint_fast32_t s_silent;
static atomic_uint_fast32_t s_dropped;

/* Pull state: only the audiosrc producer task touches these. */
static uint8_t s_raw[PULL_MAX_FRAMES * USBPCM_BYTES_PER_FRAME];
static int32_t s_lr[PULL_MAX_FRAMES * USBPCM_CHANNELS];
static usbpcm_gate_t s_gate;
static usbpcm_gain_t s_gain;
static uint32_t s_gain_gen;

static void usb_task(void *arg)
{
    (void)arg;
    for (;;) {
        tud_task();
    }
}

esp_err_t xousb_start(void)
{
    if (s_started) {
        return ESP_OK;
    }
    usbpcm_gate_reset(&s_gate);
    usbpcm_gain_init(&s_gain);
    atomic_store(&s_vol_db256, 0);
    const usb_phy_config_t phy = {
        .controller = USB_PHY_CTRL_OTG,
        .target = USB_PHY_TARGET_INT,
        .otg_mode = USB_OTG_MODE_DEVICE,
    };
    esp_err_t e = usb_new_phy(&phy, &s_phy);
    if (e != ESP_OK) {
        return e;
    }
    const tusb_rhport_init_t dev = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_AUTO };
    if (!tusb_init(0, &dev)) {
        (void)usb_del_phy(s_phy);
        return ESP_FAIL;
    }
    if (xTaskCreatePinnedToCore(usb_task, USB_TASK_NAME, USB_TASK_STACK, NULL, USB_TASK_PRIO, NULL,
                                USB_TASK_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    ESP_LOGI(TAG, "USB speaker: UAC1 48 kHz stereo 24-bit, async feedback, FIFO level %u frames",
             (unsigned)FIFO_LEVEL_FRAMES);
    return ESP_OK;
}

/* ---- sample pull (audiosrc producer task) ---- */

static void silence(audiosrc_frame_t *dst, size_t from, size_t n)
{
    for (size_t i = from; i < n; ++i) {
        dst[i].left = 0;
        dst[i].right = 0;
    }
    if (n > from) {
        (void)atomic_fetch_add(&s_silent, (uint_fast32_t)(n - from));
    }
}

static void drop_frames(size_t n)
{
    while (n > 0U) {
        const size_t k = (n < DROP_CHUNK_FRAMES) ? n : DROP_CHUNK_FRAMES;
        (void)tud_audio_read(s_raw, (uint16_t)(k * USBPCM_BYTES_PER_FRAME));
        (void)atomic_fetch_add(&s_dropped, (uint_fast32_t)k);
        n -= k;
    }
}

size_t xousb_pull(audiosrc_frame_t *dst, size_t n)
{
    if (dst == NULL) {
        return 0U;
    }
    if (n > PULL_MAX_FRAMES) {
        silence(dst, PULL_MAX_FRAMES, n);
        n = PULL_MAX_FRAMES;
    }
    if (!atomic_load(&s_streaming)) {
        usbpcm_gate_reset(&s_gate);
        silence(dst, 0U, n);
        return n;
    }
    const uint32_t gen = (uint32_t)atomic_load(&s_vol_gen);
    if (gen != s_gain_gen) {
        s_gain_gen = gen;
        usbpcm_gain_set(&s_gain, usbpcm_vol_lin((int16_t)atomic_load(&s_vol_db256), atomic_load(&s_mute)));
    }
    const size_t avail = (size_t)tud_audio_available() / USBPCM_BYTES_PER_FRAME;
    size_t drop = 0U;
    const size_t take = usbpcm_gate_plan(&s_gate, avail, n, FIFO_LEVEL_FRAMES, &drop);
    drop_frames(drop);
    size_t got = 0U;
    if (take > 0U) {
        got = (size_t)tud_audio_read(s_raw, (uint16_t)(take * USBPCM_BYTES_PER_FRAME)) / USBPCM_BYTES_PER_FRAME;
        (void)usbpcm_unpack_s24le(s_raw, got, s_lr);
        usbpcm_gain_apply(&s_gain, s_lr, got);
        for (size_t i = 0U; i < got; ++i) {
            dst[i].left = s_lr[USBPCM_CHANNELS * i];
            dst[i].right = s_lr[(USBPCM_CHANNELS * i) + 1U];
        }
    }
    silence(dst, got, n);
    return n;
}

void xousb_get_stats(xousb_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->mounted = atomic_load(&s_mounted);
    out->streaming = atomic_load(&s_streaming);
    out->host_mute = atomic_load(&s_mute);
    out->host_vol_db256 = (int16_t)atomic_load(&s_vol_db256);
    out->silent_frames = (uint32_t)atomic_load(&s_silent);
    out->dropped_frames = (uint32_t)atomic_load(&s_dropped);
}

/* ---- TinyUSB callbacks (xo_usb task) ---- */

void tud_mount_cb(void)
{
    atomic_store(&s_mounted, true);
    ESP_LOGI(TAG, "host connected");
}

void tud_umount_cb(void)
{
    atomic_store(&s_mounted, false);
    atomic_store(&s_streaming, false);
    ESP_LOGI(TAG, "host disconnected");
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *req)
{
    (void)rhport;
    if (tu_u16_low(req->wIndex) == XOUSB_ITF_AUDIO_STREAMING) {
        const bool on = (tu_u16_low(req->wValue) != 0U);
        atomic_store(&s_streaming, on);
        ESP_LOGI(TAG, "stream %s", on ? "start" : "stop");
    }
    return true;
}

bool tud_audio_set_itf_close_ep_cb(uint8_t rhport, tusb_control_request_t const *req)
{
    (void)rhport;
    if (tu_u16_low(req->wIndex) == XOUSB_ITF_AUDIO_STREAMING && tu_u16_low(req->wValue) == 0U) {
        atomic_store(&s_streaming, false);
    }
    return true;
}

void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf, audio_feedback_params_t *fb)
{
    (void)func_id;
    (void)alt_itf;
    fb->method = AUDIO_FEEDBACK_METHOD_FIFO_COUNT;
    fb->sample_freq = XOUSB_SAMPLE_RATE_HZ;
    fb->fifo_count.fifo_threshold = (uint16_t)FIFO_LEVEL_BYTES;
}

/* Sampling frequency on the data endpoint: only 48 kHz exists. */
bool tud_audio_set_req_ep_cb(uint8_t rhport, tusb_control_request_t const *req, uint8_t *buf)
{
    (void)rhport;
    if (req->bRequest != AUDIO10_CS_REQ_SET_CUR || TU_U16_HIGH(req->wValue) != AUDIO10_EP_CTRL_SAMPLING_FREQ ||
        req->wLength != SR_BYTES) {
        return false;
    }
    const uint32_t hz = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) | ((uint32_t)buf[2] << 16);
    return hz == (uint32_t)XOUSB_SAMPLE_RATE_HZ;
}

bool tud_audio_get_req_ep_cb(uint8_t rhport, tusb_control_request_t const *req)
{
    if (req->bRequest != AUDIO10_CS_REQ_GET_CUR || TU_U16_HIGH(req->wValue) != AUDIO10_EP_CTRL_SAMPLING_FREQ) {
        return false;
    }
    uint8_t hz[SR_BYTES] = { (uint8_t)(XOUSB_SAMPLE_RATE_HZ & 0xFF), (uint8_t)((XOUSB_SAMPLE_RATE_HZ >> 8) & 0xFF),
                             (uint8_t)((XOUSB_SAMPLE_RATE_HZ >> 16) & 0xFF) };
    return tud_audio_buffer_and_schedule_control_xfer(rhport, req, hz, (uint16_t)sizeof hz);
}

/* Feature unit: one mute and one volume for all channels (the master and both channel controls
 * map to the same value). Volume -60..0 dB in 1 dB steps; never a gain above unity. */
bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *req, uint8_t *buf)
{
    (void)rhport;
    if (TU_U16_HIGH(req->wIndex) != XOUSB_ENT_FEATURE_UNIT || req->bRequest != AUDIO10_CS_REQ_SET_CUR ||
        TU_U16_LOW(req->wValue) >= FU_CHANNELS) {
        return false;
    }
    const uint8_t ctrl = TU_U16_HIGH(req->wValue);
    if (ctrl == AUDIO10_FU_CTRL_MUTE && req->wLength == 1U) {
        atomic_store(&s_mute, buf[0] != 0U);
    } else if (ctrl == AUDIO10_FU_CTRL_VOLUME && req->wLength == 2U) {
        atomic_store(&s_vol_db256, usbpcm_vol_clamp((int16_t)tu_unaligned_read16(buf)));
    } else {
        return false;
    }
    (void)atomic_fetch_add(&s_vol_gen, 1U);
    return true;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *req)
{
    if (TU_U16_HIGH(req->wIndex) != XOUSB_ENT_FEATURE_UNIT || TU_U16_LOW(req->wValue) >= FU_CHANNELS) {
        return false;
    }
    const uint8_t ctrl = TU_U16_HIGH(req->wValue);
    if (ctrl == AUDIO10_FU_CTRL_MUTE && req->bRequest == AUDIO10_CS_REQ_GET_CUR) {
        uint8_t m = atomic_load(&s_mute) ? 1U : 0U;
        return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &m, 1U);
    }
    if (ctrl != AUDIO10_FU_CTRL_VOLUME) {
        return false;
    }
    int16_t v;
    switch (req->bRequest) {
    case AUDIO10_CS_REQ_GET_CUR:
        v = (int16_t)atomic_load(&s_vol_db256);
        break;
    case AUDIO10_CS_REQ_GET_MIN:
        v = (int16_t)(USBPCM_VOL_MIN_DB * USBPCM_VOL_RES_DB256);
        break;
    case AUDIO10_CS_REQ_GET_MAX:
        v = (int16_t)(USBPCM_VOL_MAX_DB * USBPCM_VOL_RES_DB256);
        break;
    case AUDIO10_CS_REQ_GET_RES:
        v = (int16_t)USBPCM_VOL_RES_DB256;
        break;
    default:
        return false;
    }
    return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &v, (uint16_t)sizeof v);
}

/*
 * USB descriptors for the xover speaker (V2-10a, ADR 0031). Layout follows the TinyUSB
 * uac2_speaker_fb example (MIT, docs/licenses.md): UAC1 at full speed, input terminal (USB
 * streaming) -> feature unit (mute, volume) -> output terminal (speaker), one streaming
 * alternate setting with an isochronous asynchronous OUT endpoint and its feedback endpoint.
 * With CONFIG_XOVER_USB_CONFIG_DRIVE a bulk-only mass-storage interface follows (V2-10b, ADR 0039).
 */
#include <stdint.h>
#include <string.h>

#include "esp_mac.h"
#include "sdkconfig.h"
#include "tusb.h"

#include "xousb_desc.h"

#define BCD_USB_2_0      0x0200U
/* 1.01 adds the config drive: a new release number makes Windows enumerate the device afresh
 * instead of reusing the cached 1.00 (speaker only) driver binding. */
#if CONFIG_XOVER_USB_CONFIG_DRIVE
#define BCD_DEVICE       0x0101U
#else
#define BCD_DEVICE       0x0100U
#endif
#define BCD_ADC_1_0      0x0100U
#define MAX_POWER_MA     100U
#define STR_MAX_CHARS    32U
#define MAC_BYTES        6U
#define HEX_PER_BYTE     2U
#define LANGID_EN_US_LO  0x09U
#define LANGID_EN_US_HI  0x04U

enum { STRID_LANGID = 0, STRID_MANUFACTURER, STRID_PRODUCT, STRID_SERIAL, STRID_AUDIO, STRID_DRIVE, STRID_COUNT };

#define SPEAKER_DESC_LEN (TUD_AUDIO10_DESC_STD_AC_LEN + TUD_AUDIO10_DESC_CS_AC_LEN(1) + \
    TUD_AUDIO10_DESC_INPUT_TERM_LEN + TUD_AUDIO10_DESC_OUTPUT_TERM_LEN + TUD_AUDIO10_DESC_FEATURE_UNIT_LEN(2) + \
    TUD_AUDIO10_DESC_STD_AS_LEN + TUD_AUDIO10_DESC_STD_AS_LEN + TUD_AUDIO10_DESC_CS_AS_INT_LEN + \
    TUD_AUDIO10_DESC_TYPE_I_FORMAT_LEN(1) + TUD_AUDIO10_DESC_STD_AS_ISO_EP_LEN + TUD_AUDIO10_DESC_CS_AS_ISO_EP_LEN + \
    TUD_AUDIO10_DESC_STD_AS_ISO_SYNC_EP_LEN)
#if CONFIG_XOVER_USB_CONFIG_DRIVE
#define DRIVE_DESC_LEN TUD_MSC_DESC_LEN
#else
#define DRIVE_DESC_LEN 0U
#endif
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + SPEAKER_DESC_LEN + DRIVE_DESC_LEN)
#define FU_CTRLS (AUDIO10_FU_CONTROL_BM_MUTE | AUDIO10_FU_CONTROL_BM_VOLUME)

static const tusb_desc_device_t k_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = BCD_USB_2_0,
    .bDeviceClass = 0x00,       /* class per interface (UAC1 has no IAD) */
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = CONFIG_XOVER_USB_VID,
    .idProduct = CONFIG_XOVER_USB_PID,
    .bcdDevice = BCD_DEVICE,
    .iManufacturer = STRID_MANUFACTURER,
    .iProduct = STRID_PRODUCT,
    .iSerialNumber = STRID_SERIAL,
    .bNumConfigurations = 0x01,
};

/* bRefresh of the feedback endpoint is 0: see the TinyUSB example (DWC2 schedules the feedback
 * every frame; Windows, macOS and Linux accept it). */
static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, XOUSB_ITF_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, MAX_POWER_MA),
    TUD_AUDIO10_DESC_STD_AC(XOUSB_ITF_AUDIO_CONTROL, 0x00, STRID_AUDIO),
    TUD_AUDIO10_DESC_CS_AC(BCD_ADC_1_0, (TUD_AUDIO10_DESC_INPUT_TERM_LEN + TUD_AUDIO10_DESC_OUTPUT_TERM_LEN +
                                         TUD_AUDIO10_DESC_FEATURE_UNIT_LEN(2)), XOUSB_ITF_AUDIO_STREAMING),
    TUD_AUDIO10_DESC_INPUT_TERM(XOUSB_ENT_INPUT_TERMINAL, AUDIO_TERM_TYPE_USB_STREAMING, 0x00, 0x02,
                                AUDIO10_CHANNEL_CONFIG_LEFT_FRONT | AUDIO10_CHANNEL_CONFIG_RIGHT_FRONT, 0x00, 0x00),
    TUD_AUDIO10_DESC_OUTPUT_TERM(XOUSB_ENT_OUTPUT_TERMINAL, AUDIO_TERM_TYPE_OUT_DESKTOP_SPEAKER, 0x00,
                                 XOUSB_ENT_FEATURE_UNIT, 0x00),
    TUD_AUDIO10_DESC_FEATURE_UNIT(XOUSB_ENT_FEATURE_UNIT, XOUSB_ENT_INPUT_TERMINAL, 0x00, FU_CTRLS, FU_CTRLS, FU_CTRLS),
    TUD_AUDIO10_DESC_STD_AS_INT(XOUSB_ITF_AUDIO_STREAMING, 0x00, 0x00, 0x00),
    TUD_AUDIO10_DESC_STD_AS_INT(XOUSB_ITF_AUDIO_STREAMING, 0x01, 0x02, 0x00),
    TUD_AUDIO10_DESC_CS_AS_INT(XOUSB_ENT_INPUT_TERMINAL, 0x00, AUDIO10_DATA_FORMAT_TYPE_I_PCM),
    TUD_AUDIO10_DESC_TYPE_I_FORMAT(CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX, CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX,
                                   CFG_TUD_AUDIO_FUNC_1_RESOLUTION_RX, XOUSB_SAMPLE_RATE_HZ),
    TUD_AUDIO10_DESC_STD_AS_ISO_EP(XOUSB_EP_AUDIO_OUT,
                                   (uint8_t)((uint8_t)TUSB_XFER_ISOCHRONOUS | (uint8_t)TUSB_ISO_EP_ATT_ASYNCHRONOUS),
                                   CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_FS, 0x01, XOUSB_EP_AUDIO_FB),
    TUD_AUDIO10_DESC_CS_AS_ISO_EP(AUDIO10_CS_AS_ISO_DATA_EP_ATT_SAMPLING_FRQ,
                                  AUDIO10_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0x0000),
    TUD_AUDIO10_DESC_STD_AS_ISO_SYNC_EP(XOUSB_EP_AUDIO_FB, 0),
#if CONFIG_XOVER_USB_CONFIG_DRIVE
    TUD_MSC_DESCRIPTOR(XOUSB_ITF_MSC, STRID_DRIVE, XOUSB_EP_MSC_OUT, XOUSB_EP_MSC_IN, XOUSB_EP_MSC_SIZE),
#endif
};
_Static_assert(sizeof k_config == CONFIG_TOTAL_LEN, "configuration descriptor length");

static const char *const k_strings[STRID_COUNT] = {
    NULL,                 /* language id, built below */
    "xover",
    "XOVER speaker",
    NULL,                 /* serial: Wi-Fi station MAC in hex */
    "XOVER speaker",
    "XOVER config drive",
};

static uint16_t s_str[STR_MAX_CHARS + 1U];

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&k_device;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return k_config;
}

static size_t serial_utf16(uint16_t *out, size_t cap)
{
    static const char k_hex[] = "0123456789ABCDEF";
    uint8_t mac[MAC_BYTES] = { 0 };
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        return 0U;
    }
    size_t n = 0U;
    for (size_t i = 0U; i < MAC_BYTES && (n + HEX_PER_BYTE) <= cap; ++i) {
        out[n++] = (uint16_t)k_hex[mac[i] >> 4];
        out[n++] = (uint16_t)k_hex[mac[i] & 0x0FU];
    }
    return n;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    size_t n = 0U;
    if (index == STRID_LANGID) {
        s_str[1] = (uint16_t)(LANGID_EN_US_LO | (LANGID_EN_US_HI << 8));
        n = 1U;
    } else if (index == STRID_SERIAL) {
        n = serial_utf16(&s_str[1], STR_MAX_CHARS);
    } else if (index < STRID_COUNT && k_strings[index] != NULL) {
        const char *str = k_strings[index];
        n = strlen(str);
        if (n > STR_MAX_CHARS) {
            n = STR_MAX_CHARS;
        }
        for (size_t i = 0U; i < n; ++i) {
            s_str[1U + i] = (uint16_t)(uint8_t)str[i];
        }
    } else {
        return NULL;
    }
    s_str[0] = (uint16_t)(((uint16_t)TUSB_DESC_STRING << 8) | (uint16_t)((2U * n) + 2U));
    return s_str;
}

/*
 * TinyUSB configuration for the xover USB speaker (V2-10a, ADR 0031). Added to the TinyUSB
 * component's include path by xousb/CMakeLists.txt. Full speed (the ESP32-S3 OTG PHY), one
 * UAC1 function: stereo 48 kHz 24-bit (3-byte subframes) OUT with an asynchronous feedback
 * endpoint (FIFO count method), and with CONFIG_XOVER_USB_CONFIG_DRIVE one mass-storage function
 * (the config drive, V2-10b, ADR 0039). No other class is enabled.
 */
#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined by the TinyUSB component
#endif

#include "sdkconfig.h"

#define CFG_TUSB_RHPORT0_MODE      (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)
#define CFG_TUSB_OS                OPT_OS_FREERTOS
#define CFG_TUSB_OS_INC_PATH       freertos/
#define CFG_TUSB_DEBUG             0
#define CFG_TUD_ENABLED            1
#define CFG_TUD_MAX_SPEED          OPT_MODE_FULL_SPEED
#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN         __attribute__((aligned(4)))
#define CFG_TUD_ENDPOINT0_SIZE     64

#define CFG_TUD_AUDIO              1
#define CFG_TUD_CDC                0
#if CONFIG_XOVER_USB_CONFIG_DRIVE
#define CFG_TUD_MSC                1
#define CFG_TUD_MSC_EP_BUFSIZE     512
#else
#define CFG_TUD_MSC                0
#endif
#define CFG_TUD_HID                0
#define CFG_TUD_MIDI               0
#define CFG_TUD_VENDOR             0

#define XOUSB_SAMPLE_RATE_HZ       48000
#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX         2
#define CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX 3
#define CFG_TUD_AUDIO_FUNC_1_RESOLUTION_RX         24
#define CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE_FS    XOUSB_SAMPLE_RATE_HZ
/* (48 + 1) frames x 6 bytes = 294 bytes: one frame more than nominal for the feedback to work. */
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_FS          TUD_AUDIO_EP_SIZE(false, CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE_FS, CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_RX, CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX)
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX         CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_FS
/* 12 packets (about 12 ms). The feedback regulates the FIFO to half of it (6 ms), which the
 * audiosrc producer drains in 64-frame (1.33 ms) steps. */
#define XOUSB_FIFO_PACKETS                         12
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ      (XOUSB_FIFO_PACKETS * CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX)
#define CFG_TUD_AUDIO_ENABLE_EP_OUT                1
#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP           1

#endif /* TUSB_CONFIG_H_ */

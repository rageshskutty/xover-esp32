/* ADR 0023 D10: console task. Core 0. Parsing is xocons_parse.c.
 * V2-10a (ADR 0031): with CONFIG_XOVER_USB_AUDIO the USB PHY belongs to the USB speaker, so the
 * console runs on UART0 (the boot-log port) instead of USB Serial/JTAG. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#if CONFIG_XOVER_USB_AUDIO
#include "driver/uart.h"
#else
#include "driver/usb_serial_jtag.h"
#endif
#include "esp_err.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "adminwin_idf.h"
#include "xocons.h"
#include "xocons_parse.h"
#include "xoprov.h"
#include "xosec.h"
#include "xosec_nvs.h"
#include "xouserap.h"

#define CONS_BUF_BYTES     512U
#define CONS_TASK_NAME     "xo_cons"
#define CONS_TASK_PRIO     3U
#define CONS_TASK_STACK    4096U
#define CONS_TASK_CORE     0
#define CONS_READ_MS       100U
#define CONS_WRITE_MS      100U
#define CONS_REBOOT_MS     100U
#define CONS_REPLY_CAP     96U
#define CONS_STATUS_CAP    128U
#define CONS_SECRET_ECHO   '*'

static const char *const k_secret_prefix[] = { "wifi set ", "token set ", "userap set " };
#define CONS_SECRET_PREFIXES (sizeof(k_secret_prefix) / sizeof(k_secret_prefix[0]))

void xoapp_reload_token(void);
__attribute__((weak)) void xoapp_reload_token(void) {}

static xocons_status_fn s_status;

#if CONFIG_XOVER_USB_AUDIO
#define CONS_UART UART_NUM_0

static esp_err_t cons_port_install(void)
{
    return uart_driver_install(CONS_UART, (int)CONS_BUF_BYTES, (int)CONS_BUF_BYTES, 0, NULL, 0);
}

static int cons_port_read(uint8_t *c)
{
    return uart_read_bytes(CONS_UART, c, 1U, pdMS_TO_TICKS(CONS_READ_MS));
}

static void cons_port_write(const void *p, size_t n)
{
    (void)uart_write_bytes(CONS_UART, p, n);
}
#else
static esp_err_t cons_port_install(void)
{
    usb_serial_jtag_driver_config_t cfg = {
        .tx_buffer_size = CONS_BUF_BYTES,
        .rx_buffer_size = CONS_BUF_BYTES,
    };
    return usb_serial_jtag_driver_install(&cfg);
}

static int cons_port_read(uint8_t *c)
{
    return usb_serial_jtag_read_bytes(c, 1U, pdMS_TO_TICKS(CONS_READ_MS));
}

static void cons_port_write(const void *p, size_t n)
{
    (void)usb_serial_jtag_write_bytes(p, n, pdMS_TO_TICKS(CONS_WRITE_MS));
}
#endif

static void cons_write(const char *s)
{
    cons_port_write(s, strlen(s));
}

static void cons_reply(const char *s)
{
    cons_write(s);
    cons_write("\r\n");
}

static void cons_wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n-- > 0U) {
        *v++ = 0U;
    }
}

static char cons_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

/* True once the line (including the byte just stored) is past "wifi set " or "token set ". */
static bool cons_line_is_secret(const char *line, size_t len)
{
    for (size_t p = 0U; p < CONS_SECRET_PREFIXES; p++) {
        const char *pre = k_secret_prefix[p];
        const size_t n = strlen(pre);
        if (len <= n) {
            continue;
        }
        bool match = true;
        for (size_t i = 0U; i < n; i++) {
            if (cons_lower(line[i]) != pre[i]) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

static const char *cons_err_str(xocons_err_t e)
{
    switch (e) {
    case XOCONS_E_PARAM:    return "ERR E_PARAM";
    case XOCONS_E_UNKNOWN:  return "ERR E_UNKNOWN";
    case XOCONS_E_ARGS:     return "ERR E_ARGS";
    case XOCONS_E_TOO_LONG: return "ERR E_TOO_LONG";
    case XOCONS_OK:
    default:                return "ERR E_INTERNAL";
    }
}

static void cons_reply_esp(esp_err_t e, const char *ok_text)
{
    if (e == ESP_OK) {
        cons_reply(ok_text);
        return;
    }
    char buf[CONS_REPLY_CAP];
    buf[0] = '\0';
    (void)strncat(buf, "ERR ", sizeof(buf) - 1U);
    (void)strncat(buf, esp_err_to_name(e), sizeof(buf) - strlen(buf) - 1U);
    cons_reply(buf);
}

static void cons_token_set(const xocons_req_t *req)
{
    uint8_t tok[XOSEC_TOKEN_BYTES];
    const xosec_err_t xe = xosec_hex_to_token(req->token_hex, strlen(req->token_hex), tok);
    if (xe != XOSEC_OK) {
        cons_reply("ERR E_FORMAT");
        return;
    }
    const esp_err_t e = xosec_nvs_token_set(tok);
    cons_wipe(tok, sizeof(tok));
    if (e == ESP_OK) {
        xoapp_reload_token();
    }
    cons_reply_esp(e, "OK");
}

static void cons_token_gen(void)
{
    uint8_t tok[XOSEC_TOKEN_BYTES];
    char hex[XOSEC_TOKEN_HEX + 1U];
    char buf[CONS_REPLY_CAP];
    const esp_err_t e = xosec_nvs_token_gen(tok);
    if (e != ESP_OK) {
        cons_wipe(tok, sizeof(tok));
        cons_reply_esp(e, "OK");
        return;
    }
    xosec_token_to_hex(tok, hex);
    cons_wipe(tok, sizeof(tok));
    buf[0] = '\0';
    (void)strncat(buf, "OK ", sizeof(buf) - 1U);
    (void)strncat(buf, hex, sizeof(buf) - strlen(buf) - 1U);
    cons_wipe(hex, sizeof(hex));
    xoapp_reload_token();
    cons_reply(buf);
    cons_wipe(buf, sizeof(buf));
}

static void cons_prov_start(void)
{
    const esp_err_t e = xoprov_request();
    if (e != ESP_OK) {
        cons_reply_esp(e, "OK");
        return;
    }
    cons_reply("OK rebooting into provisioning mode");
    vTaskDelay(pdMS_TO_TICKS(CONS_REBOOT_MS));
    esp_restart();
}

static void cons_prov_show(void)
{
    char secret[XOPROV_POP_CAP];
    char buf[CONS_REPLY_CAP];
    const esp_err_t e = xoprov_pop_get(secret);
    if (e != ESP_OK) {
        cons_wipe(secret, sizeof(secret));
        cons_reply_esp(e, "OK");
        return;
    }
    buf[0] = '\0';
    (void)strncat(buf, "OK ", sizeof(buf) - 1U);
    (void)strncat(buf, secret, sizeof(buf) - strlen(buf) - 1U);
    cons_wipe(secret, sizeof(secret));
    cons_reply(buf);
    cons_wipe(buf, sizeof(buf));
}

static void cons_status(void)
{
    char buf[CONS_STATUS_CAP];
    buf[0] = '\0';
    if (s_status != NULL) {
        s_status(buf, sizeof(buf));
    }
    buf[sizeof(buf) - 1U] = '\0';
    cons_reply(buf);
}

static void cons_userap_show(void)
{
    char buf[XOUSERAP_SHOW_CAP];
    xouserap_show(buf, sizeof(buf));
    cons_reply(buf);
    cons_wipe(buf, sizeof(buf));
}

static void cons_handle_line(const char *line, size_t len)
{
    xocons_req_t req;
    const xocons_err_t pe = xocons_parse_line(line, len, &req);
    if (pe != XOCONS_OK) {
        cons_reply(cons_err_str(pe));
        cons_wipe(&req, sizeof(req));
        return;
    }
    switch (req.cmd) {
    case XOCONS_CMD_HELP:
        cons_write(xocons_help_text());
        break;
    case XOCONS_CMD_STATUS:
        cons_status();
        break;
    case XOCONS_CMD_WIFI_SET:
        cons_reply_esp(xosec_nvs_wifi_set(req.ssid, req.pass), "OK reboot to apply");
        break;
    case XOCONS_CMD_WIFI_CLEAR:
        cons_reply_esp(xosec_nvs_wifi_clear(), "OK reboot to apply");
        break;
    case XOCONS_CMD_TOKEN_SET:
        cons_token_set(&req);
        break;
    case XOCONS_CMD_TOKEN_GEN:
        cons_token_gen();
        break;
    case XOCONS_CMD_TOKEN_CLEAR:
        cons_reply_esp(xosec_nvs_token_clear(), "OK");
        break;
    case XOCONS_CMD_ADMIN_ARM:
        cons_reply_esp(adminwin_idf_serial_arm(), "OK");
        break;
    case XOCONS_CMD_USERAP_SET:
        cons_reply_esp(xouserap_set_pass(req.pass), "OK");
        break;
    case XOCONS_CMD_USERAP_SHOW:
        cons_userap_show();
        break;
    case XOCONS_CMD_USERAP_OFF:
        cons_reply_esp(xouserap_set_enabled(false), "OK");
        break;
    case XOCONS_CMD_USERAP_ON:
        cons_reply_esp(xouserap_set_enabled(true), "OK");
        break;
    case XOCONS_CMD_USERAP_SETUP:
        cons_reply_esp(xouserap_portal_request(), "OK");
        break;
    case XOCONS_CMD_PROV_START:
        cons_prov_start();
        break;
    case XOCONS_CMD_PROV_POP:
        cons_prov_show();
        break;
    case XOCONS_CMD_REBOOT:
        cons_reply("OK");
        vTaskDelay(pdMS_TO_TICKS(CONS_REBOOT_MS));
        esp_restart();
        break;
    case XOCONS_CMD_NONE:
    default:
        break;
    }
    cons_wipe(&req, sizeof(req));
}

static void cons_task(void *arg)
{
    (void)arg;
    char line[XOCONS_LINE_MAX];
    size_t len = 0U;
    bool overflow = false;
    uint8_t c;

    for (;;) {
        if (cons_port_read(&c) != 1) {
            continue;
        }
        if (c == (uint8_t)'\r' || c == (uint8_t)'\n') {
            cons_write("\r\n");
            if (overflow) {
                cons_reply("ERR E_TOO_LONG");
            } else if (len > 0U) {
                cons_handle_line(line, len);
            }
            cons_wipe(line, sizeof(line));
            len = 0U;
            overflow = false;
            continue;
        }
        if (overflow) {
            continue;
        }
        if (len >= XOCONS_LINE_MAX) {
            overflow = true;
            continue;
        }
        line[len++] = (char)c;
        if (c >= 0x20U && c < 0x7FU) {
            const char echo = cons_line_is_secret(line, len) ? CONS_SECRET_ECHO : (char)c;
            cons_port_write(&echo, 1U);
        }
    }
}

esp_err_t xocons_start(xocons_status_fn status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_status = status;
    const esp_err_t e = cons_port_install();
    if (e != ESP_OK) {
        return e;
    }
    const BaseType_t ok = xTaskCreatePinnedToCore(cons_task, CONS_TASK_NAME, CONS_TASK_STACK, NULL,
                                                  CONS_TASK_PRIO, NULL, CONS_TASK_CORE);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

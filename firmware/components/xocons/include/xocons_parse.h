#pragma once
/* ADR 0023 D10: USB Serial/JTAG console line parser (pure, host-testable). */
#include <stddef.h>
#include <stdint.h>
#define XOCONS_LINE_MAX 160U
#define XOCONS_SSID_MAX 32U
#define XOCONS_PASS_MAX 64U
#define XOCONS_USERAP_PASS_MIN 8U /* WPA2-PSK passphrase of the user access point, 8..63 characters */
#define XOCONS_USERAP_PASS_MAX 63U
typedef enum { XOCONS_CMD_NONE = 0, XOCONS_CMD_HELP, XOCONS_CMD_STATUS, XOCONS_CMD_WIFI_SET,
               XOCONS_CMD_WIFI_CLEAR, XOCONS_CMD_TOKEN_SET, XOCONS_CMD_TOKEN_GEN,
               XOCONS_CMD_TOKEN_CLEAR, XOCONS_CMD_ADMIN_ARM, XOCONS_CMD_REBOOT, XOCONS_CMD_USERAP_SET,
               XOCONS_CMD_USERAP_SHOW, XOCONS_CMD_USERAP_OFF, XOCONS_CMD_USERAP_ON,
               XOCONS_CMD_PROV_START, XOCONS_CMD_PROV_POP,
               XOCONS_CMD_USERAP_SETUP /* V2-13: open the setup network (ADR 0034) */ } xocons_cmd_t;
typedef struct {
    xocons_cmd_t cmd;
    char ssid[XOCONS_SSID_MAX + 1U];
    char pass[XOCONS_PASS_MAX + 1U];
    char token_hex[64U + 1U];
} xocons_req_t;
typedef enum { XOCONS_OK = 0, XOCONS_E_PARAM, XOCONS_E_UNKNOWN, XOCONS_E_ARGS, XOCONS_E_TOO_LONG } xocons_err_t;
/* line need not be NUL terminated. On error *out is zeroed. */
xocons_err_t xocons_parse_line(const char *line, size_t len, xocons_req_t *out);
const char *xocons_help_text(void); /* one line per command, no secrets */

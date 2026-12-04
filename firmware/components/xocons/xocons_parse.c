/* ADR 0023 D10: USB console line parser. Pure C, no allocation, no logging. */
#include "xocons_parse.h"

#include <stdbool.h>
#include <string.h>

#define XOCONS_TOKEN_HEX_LEN 64U
#define XOCONS_WORDS_KEPT 4U
#define XOCONS_CHAR_MIN 0x20
#define XOCONS_CHAR_MAX 0x7E

typedef struct {
    size_t n;
    const char *p[XOCONS_WORDS_KEPT];
    size_t len[XOCONS_WORDS_KEPT];
} words_t;

static bool is_printable(char c)
{
    return (c >= XOCONS_CHAR_MIN) && (c <= XOCONS_CHAR_MAX);
}

static bool is_hex(char c)
{
    return ((c >= '0') && (c <= '9')) || ((c >= 'a') && (c <= 'f')) || ((c >= 'A') && (c <= 'F'));
}

static void split_words(const char *s, size_t n, words_t *w)
{
    size_t i = 0U;
    w->n = 0U;
    while (i < n) {
        size_t start;
        while ((i < n) && (s[i] == ' ')) {
            ++i;
        }
        if (i >= n) {
            break;
        }
        start = i;
        while ((i < n) && (s[i] != ' ')) {
            ++i;
        }
        if (w->n < XOCONS_WORDS_KEPT) {
            w->p[w->n] = &s[start];
            w->len[w->n] = i - start;
        }
        ++w->n;
    }
}

static bool word_eq(const words_t *w, size_t idx, const char *lit)
{
    size_t l = strlen(lit);
    return (idx < w->n) && (w->len[idx] == l) && (memcmp(w->p[idx], lit, l) == 0);
}

/* Copies word idx into dst (cap bytes incl. NUL). False if the word is longer than max. */
static bool copy_word(const words_t *w, size_t idx, size_t max, char *dst)
{
    if (w->len[idx] > max) {
        return false;
    }
    memcpy(dst, w->p[idx], w->len[idx]);
    dst[w->len[idx]] = '\0';
    return true;
}

static xocons_err_t fixed(const words_t *w, size_t count, xocons_cmd_t cmd, xocons_req_t *out)
{
    if (w->n != count) {
        return XOCONS_E_ARGS;
    }
    out->cmd = cmd;
    return XOCONS_OK;
}

static xocons_err_t parse_wifi(const words_t *w, xocons_req_t *out)
{
    if (w->n < 2U) {
        return XOCONS_E_ARGS;
    }
    if (word_eq(w, 1U, "set")) {
        if ((w->n != 3U) && (w->n != 4U)) {
            return XOCONS_E_ARGS;
        }
        if (!copy_word(w, 2U, XOCONS_SSID_MAX, out->ssid)) {
            return XOCONS_E_ARGS;
        }
        if ((w->n == 4U) && !copy_word(w, 3U, XOCONS_PASS_MAX, out->pass)) {
            return XOCONS_E_ARGS;
        }
        out->cmd = XOCONS_CMD_WIFI_SET;
        return XOCONS_OK;
    }
    if (word_eq(w, 1U, "clear")) {
        return fixed(w, 2U, XOCONS_CMD_WIFI_CLEAR, out);
    }
    return XOCONS_E_UNKNOWN;
}

static xocons_err_t parse_token(const words_t *w, xocons_req_t *out)
{
    size_t i;
    if (w->n < 2U) {
        return XOCONS_E_ARGS;
    }
    if (word_eq(w, 1U, "set")) {
        if (w->n != 3U) {
            return XOCONS_E_ARGS;
        }
        if (w->len[2U] != XOCONS_TOKEN_HEX_LEN) {
            return XOCONS_E_ARGS;
        }
        for (i = 0U; i < XOCONS_TOKEN_HEX_LEN; ++i) {
            if (!is_hex(w->p[2U][i])) {
                return XOCONS_E_ARGS;
            }
        }
        if (!copy_word(w, 2U, XOCONS_TOKEN_HEX_LEN, out->token_hex)) {
            return XOCONS_E_ARGS;
        }
        out->cmd = XOCONS_CMD_TOKEN_SET;
        return XOCONS_OK;
    }
    if (word_eq(w, 1U, "gen")) {
        return fixed(w, 2U, XOCONS_CMD_TOKEN_GEN, out);
    }
    if (word_eq(w, 1U, "clear")) {
        return fixed(w, 2U, XOCONS_CMD_TOKEN_CLEAR, out);
    }
    return XOCONS_E_UNKNOWN;
}

static xocons_err_t parse_admin(const words_t *w, xocons_req_t *out)
{
    if (w->n < 2U) {
        return XOCONS_E_ARGS;
    }
    if (word_eq(w, 1U, "arm")) {
        return fixed(w, 2U, XOCONS_CMD_ADMIN_ARM, out);
    }
    return XOCONS_E_UNKNOWN;
}

static xocons_err_t parse_userap(const words_t *w, xocons_req_t *out)
{
    if (w->n < 2U) {
        return XOCONS_E_ARGS;
    }
    if (word_eq(w, 1U, "set")) {
        if ((w->n != 3U) || (w->len[2U] < XOCONS_USERAP_PASS_MIN) ||
            !copy_word(w, 2U, XOCONS_USERAP_PASS_MAX, out->pass)) {
            return XOCONS_E_ARGS;
        }
        out->cmd = XOCONS_CMD_USERAP_SET;
        return XOCONS_OK;
    }
    if (word_eq(w, 1U, "show")) {
        return fixed(w, 2U, XOCONS_CMD_USERAP_SHOW, out);
    }
    if (word_eq(w, 1U, "off")) {
        return fixed(w, 2U, XOCONS_CMD_USERAP_OFF, out);
    }
    if (word_eq(w, 1U, "on")) {
        return fixed(w, 2U, XOCONS_CMD_USERAP_ON, out);
    }
    if (word_eq(w, 1U, "setup")) {
        return fixed(w, 2U, XOCONS_CMD_USERAP_SETUP, out);
    }
    return XOCONS_E_UNKNOWN;
}

static xocons_err_t parse_prov(const words_t *w, xocons_req_t *out)
{
    if (w->n < 2U) {
        return XOCONS_E_ARGS;
    }
    if (word_eq(w, 1U, "start")) {
        return fixed(w, 2U, XOCONS_CMD_PROV_START, out);
    }
    if (word_eq(w, 1U, "pop")) {
        return fixed(w, 2U, XOCONS_CMD_PROV_POP, out);
    }
    return XOCONS_E_UNKNOWN;
}

static xocons_err_t dispatch(const words_t *w, xocons_req_t *out)
{
    if (w->n == 0U) {
        return XOCONS_OK;
    }
    if (word_eq(w, 0U, "help")) {
        return fixed(w, 1U, XOCONS_CMD_HELP, out);
    }
    if (word_eq(w, 0U, "status")) {
        return fixed(w, 1U, XOCONS_CMD_STATUS, out);
    }
    if (word_eq(w, 0U, "reboot")) {
        return fixed(w, 1U, XOCONS_CMD_REBOOT, out);
    }
    if (word_eq(w, 0U, "wifi")) {
        return parse_wifi(w, out);
    }
    if (word_eq(w, 0U, "token")) {
        return parse_token(w, out);
    }
    if (word_eq(w, 0U, "admin")) {
        return parse_admin(w, out);
    }
    if (word_eq(w, 0U, "userap")) {
        return parse_userap(w, out);
    }
    if (word_eq(w, 0U, "prov")) {
        return parse_prov(w, out);
    }
    return XOCONS_E_UNKNOWN;
}

xocons_err_t xocons_parse_line(const char *line, size_t len, xocons_req_t *out)
{
    xocons_err_t err;
    words_t words;
    size_t i;

    if ((out == NULL) || (line == NULL)) {
        if (out != NULL) {
            memset(out, 0, sizeof *out);
        }
        return XOCONS_E_PARAM;
    }
    memset(out, 0, sizeof *out);

    if (len > XOCONS_LINE_MAX) {
        return XOCONS_E_TOO_LONG;
    }
    while ((len > 0U) && ((line[len - 1U] == '\r') || (line[len - 1U] == '\n'))) {
        --len;
    }
    for (i = 0U; i < len; ++i) {
        if (!is_printable(line[i])) {
            return XOCONS_E_ARGS;
        }
    }

    split_words(line, len, &words);
    err = dispatch(&words, out);
    if (err != XOCONS_OK) {
        memset(out, 0, sizeof *out);
    }
    return err;
}

const char *xocons_help_text(void)
{
    return "help\n"
           "status\n"
           "wifi set <ssid> [<pass>]\n"
           "wifi clear\n"
           "token set <hex64>\n"
           "token gen\n"
           "token clear\n"
           "admin arm\n"
           "userap set <pass>\n"
           "userap show\n"
           "userap off\n"
           "userap on\n"
           "userap setup\n"
           "prov start\n"
           "prov pop\n"
           "reboot\n";
}

/*
 * Admin window state machine (ADR 0014 section 6 P3, ADR 0022). Core 0.
 *
 * Fields of adminwin_t:
 *   btn_down     last button sample; init assumes "held" so a release must be
 *                seen before any press counts (a hold from reset is ignored).
 *   btn_armed    the current press began after boot finished and has not yet
 *                opened or closed the window (one action per press).
 *   open_ms      start of the window (total length cfg.window_ms).
 *   wait_since   start of the current wait for a station (cfg.connect_timeout_ms);
 *                restarts when the last station leaves.
 *   generation   increments on every open and close (the glue uses it to
 *                restart the LED phase and to log transitions).
 */
#include "admin_window.h"

static bool elapsed(uint32_t now_ms, uint32_t since_ms, uint32_t span_ms)
{
    return (uint32_t)(now_ms - since_ms) >= span_ms;
}

static void open_window(adminwin_t *aw, adminwin_arm_src_t src, uint32_t now_ms)
{
    aw->state = ADMINWIN_WAIT_STATION;
    aw->arm_src = src;
    aw->last_reason = ADMINWIN_REASON_NONE;
    aw->open_ms = now_ms;
    aw->wait_since_ms = now_ms;
    aw->auth_fails = 0U;
    aw->auth_fail_seen = false;
    aw->last_fail_ms = 0U;
    aw->generation++;
}

static void close_window(adminwin_t *aw, adminwin_reason_t reason)
{
    aw->state = ADMINWIN_CLOSED;
    aw->arm_src = ADMINWIN_ARM_NONE;
    aw->last_reason = reason;
    aw->generation++;
}

adminwin_cfg_t adminwin_default_cfg(uint32_t connect_timeout_ms)
{
    const adminwin_cfg_t cfg = {
        .hold_ms = ADMINWIN_HOLD_MS,
        .window_ms = ADMINWIN_WINDOW_MS,
        .connect_timeout_ms = connect_timeout_ms,
        .max_auth_fail = ADMINWIN_MAX_AUTH_FAIL,
    };
    return cfg;
}

adminwin_err_t adminwin_init(adminwin_t *aw, const adminwin_cfg_t *cfg)
{
    if (aw == NULL || cfg == NULL || cfg->hold_ms == 0U || cfg->window_ms == 0U ||
        cfg->connect_timeout_ms == 0U || cfg->connect_timeout_ms > cfg->window_ms ||
        cfg->max_auth_fail == 0U) {
        return ADMINWIN_E_PARAM;
    }
    const adminwin_t fresh = {
        .cfg = *cfg,
        .state = ADMINWIN_CLOSED,
        .last_reason = ADMINWIN_REASON_NONE,
        .arm_src = ADMINWIN_ARM_NONE,
        .boot_finished = false,
        .btn_down = true,
        .btn_armed = false,
    };
    *aw = fresh;
    return ADMINWIN_OK;
}

void adminwin_boot_finished(adminwin_t *aw, uint32_t now_ms)
{
    (void)now_ms;
    if (aw != NULL) {
        aw->boot_finished = true;
    }
}

void adminwin_tick(adminwin_t *aw, uint32_t now_ms)
{
    if (aw == NULL || aw->state == ADMINWIN_CLOSED) {
        return;
    }
    if (elapsed(now_ms, aw->open_ms, aw->cfg.window_ms)) {
        close_window(aw, ADMINWIN_REASON_WINDOW_TIMEOUT);
    } else if (aw->state == ADMINWIN_WAIT_STATION &&
               elapsed(now_ms, aw->wait_since_ms, aw->cfg.connect_timeout_ms)) {
        close_window(aw, ADMINWIN_REASON_CONNECT_TIMEOUT);
    }
}

void adminwin_button(adminwin_t *aw, bool pressed, uint32_t now_ms)
{
    if (aw == NULL) {
        return;
    }
    adminwin_tick(aw, now_ms);
    if (!pressed) {
        aw->btn_down = false;
        aw->btn_armed = false;
        return;
    }
    if (!aw->btn_down) {
        aw->btn_down = true;
        aw->btn_since_ms = now_ms;
        aw->btn_armed = aw->boot_finished;
    }
    if (aw->btn_armed && elapsed(now_ms, aw->btn_since_ms, aw->cfg.hold_ms)) {
        aw->btn_armed = false;
        if (aw->state == ADMINWIN_CLOSED) {
            open_window(aw, ADMINWIN_ARM_BUTTON, now_ms);
        } else {
            close_window(aw, ADMINWIN_REASON_SECOND_HOLD);
        }
    }
}

adminwin_err_t adminwin_serial_arm(adminwin_t *aw, uint32_t now_ms)
{
    if (aw == NULL) {
        return ADMINWIN_E_PARAM;
    }
    adminwin_tick(aw, now_ms);
    if (!aw->boot_finished || aw->state != ADMINWIN_CLOSED) {
        return ADMINWIN_E_STATE;
    }
    open_window(aw, ADMINWIN_ARM_SERIAL, now_ms);
    return ADMINWIN_OK;
}

void adminwin_station(adminwin_t *aw, bool associated, uint32_t now_ms)
{
    if (aw == NULL) {
        return;
    }
    adminwin_tick(aw, now_ms);
    if (aw->state == ADMINWIN_CLOSED) {
        return;
    }
    if (associated) {
        aw->state = ADMINWIN_CONNECTED;
    } else if (aw->state == ADMINWIN_CONNECTED) {
        aw->state = ADMINWIN_WAIT_STATION;
        aw->wait_since_ms = now_ms;
    }
}

void adminwin_ap_failed(adminwin_t *aw, uint32_t now_ms)
{
    (void)now_ms;
    if (aw != NULL && aw->state != ADMINWIN_CLOSED) {
        close_window(aw, ADMINWIN_REASON_AP_FAIL);
    }
}

bool adminwin_auth_allowed(const adminwin_t *aw, uint32_t now_ms)
{
    if (aw == NULL || aw->state == ADMINWIN_CLOSED ||
        elapsed(now_ms, aw->open_ms, aw->cfg.window_ms)) {
        return false;
    }
    return !aw->auth_fail_seen || elapsed(now_ms, aw->last_fail_ms, ADMINWIN_AUTH_RETRY_MS);
}

adminwin_err_t adminwin_auth_fail(adminwin_t *aw, uint32_t now_ms)
{
    if (aw == NULL) {
        return ADMINWIN_E_PARAM;
    }
    adminwin_tick(aw, now_ms);
    if (aw->state == ADMINWIN_CLOSED) {
        return ADMINWIN_E_STATE;
    }
    aw->auth_fails++;
    aw->auth_fail_seen = true;
    aw->last_fail_ms = now_ms;
    if (aw->auth_fails >= aw->cfg.max_auth_fail) {
        close_window(aw, ADMINWIN_REASON_AUTH_FAIL);
    }
    return ADMINWIN_OK;
}

adminwin_err_t adminwin_commit(adminwin_t *aw, uint32_t now_ms)
{
    if (aw == NULL) {
        return ADMINWIN_E_PARAM;
    }
    adminwin_tick(aw, now_ms);
    if (aw->state == ADMINWIN_CLOSED) {
        return ADMINWIN_E_STATE;
    }
    close_window(aw, ADMINWIN_REASON_COMMIT);
    return ADMINWIN_OK;
}

adminwin_state_t adminwin_state(const adminwin_t *aw)
{
    return (aw == NULL) ? ADMINWIN_CLOSED : aw->state;
}

bool adminwin_is_open(const adminwin_t *aw)
{
    return adminwin_state(aw) != ADMINWIN_CLOSED;
}

bool adminwin_ap_on(const adminwin_t *aw)
{
    return adminwin_is_open(aw);
}

bool adminwin_mute_required(const adminwin_t *aw)
{
    return adminwin_is_open(aw);
}

adminwin_led_t adminwin_led(const adminwin_t *aw)
{
    switch (adminwin_state(aw)) {
    case ADMINWIN_WAIT_STATION:
        return ADMINWIN_LED_FAST;
    case ADMINWIN_CONNECTED:
        return ADMINWIN_LED_SLOW;
    case ADMINWIN_CLOSED:
    default:
        return ADMINWIN_LED_OFF;
    }
}

adminwin_reason_t adminwin_last_reason(const adminwin_t *aw)
{
    return (aw == NULL) ? ADMINWIN_REASON_NONE : aw->last_reason;
}

adminwin_arm_src_t adminwin_arm_source(const adminwin_t *aw)
{
    return (aw == NULL) ? ADMINWIN_ARM_NONE : aw->arm_src;
}

uint32_t adminwin_generation(const adminwin_t *aw)
{
    return (aw == NULL) ? 0U : aw->generation;
}

const char *adminwin_reason_str(adminwin_reason_t r)
{
    switch (r) {
    case ADMINWIN_REASON_NONE:            return "none";
    case ADMINWIN_REASON_COMMIT:          return "commit";
    case ADMINWIN_REASON_WINDOW_TIMEOUT:  return "window_timeout";
    case ADMINWIN_REASON_CONNECT_TIMEOUT: return "connect_timeout";
    case ADMINWIN_REASON_SECOND_HOLD:     return "second_hold";
    case ADMINWIN_REASON_AUTH_FAIL:       return "auth_fail";
    case ADMINWIN_REASON_AP_FAIL:         return "ap_fail";
    default:                              return "unknown";
    }
}

bool adminwin_led_level(adminwin_led_t pattern, uint32_t elapsed_ms)
{
    switch (pattern) {
    case ADMINWIN_LED_FAST:
        return (elapsed_ms % ADMINWIN_LED_FAST_PERIOD_MS) < ADMINWIN_LED_FAST_ON_MS;
    case ADMINWIN_LED_SLOW:
        return (elapsed_ms % ADMINWIN_LED_SLOW_PERIOD_MS) < ADMINWIN_LED_SLOW_ON_MS;
    case ADMINWIN_LED_OFF:
    default:
        return false;
    }
}

int adminwin_secret_equal(const uint8_t *expected, size_t expected_len,
                          const uint8_t *provided, size_t provided_len,
                          size_t max_len)
{
    if (expected == NULL || provided == NULL || max_len == 0U ||
        expected_len == 0U || expected_len > max_len ||
        provided_len == 0U || provided_len > max_len) {
        return 0;
    }
    /* Visit every index up to max_len; the branches depend on lengths only. */
    uint32_t diff = (expected_len == provided_len) ? 0U : 1U;
    for (size_t i = 0U; i < max_len; i++) {
        const uint8_t a = (i < expected_len) ? expected[i] : 0U;
        const uint8_t b = (i < provided_len) ? provided[i] : 0U;
        diff |= (uint32_t)(a ^ b);
    }
    return (diff == 0U) ? 1 : 0;
}

size_t adminwin_default_ssid(const uint8_t mac[6], char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    const size_t prefix_len = sizeof(ADMINWIN_SSID_PREFIX) - 1U;
    if (mac == NULL || out == NULL || cap < ADMINWIN_SSID_DEFAULT_BUF) {
        return 0U;
    }
    for (size_t i = 0U; i < prefix_len; i++) {
        out[i] = ADMINWIN_SSID_PREFIX[i];
    }
    out[prefix_len + 0U] = hex[(mac[4] >> 4) & 0x0FU];
    out[prefix_len + 1U] = hex[mac[4] & 0x0FU];
    out[prefix_len + 2U] = hex[(mac[5] >> 4) & 0x0FU];
    out[prefix_len + 3U] = hex[mac[5] & 0x0FU];
    out[prefix_len + 4U] = '\0';
    return prefix_len + 4U;
}

static bool netmask_contiguous(uint32_t mask)
{
    /* Ones from the top, then zeros: ~mask + 1 is a power of two (or 0 for /0). */
    const uint32_t inv = ~mask;
    return mask != 0U && (inv & (inv + 1U)) == 0U;
}

bool adminwin_request_on_admin_ap(uint32_t local_ip, uint32_t peer_ip,
                                  uint32_t ap_ip, uint32_t ap_netmask)
{
    if (ap_ip == 0U || !netmask_contiguous(ap_netmask) || local_ip != ap_ip) {
        return false;
    }
    const uint32_t net = ap_ip & ap_netmask;
    const uint32_t bcast = net | ~ap_netmask;
    return (peer_ip & ap_netmask) == net && peer_ip != ap_ip &&
           peer_ip != net && peer_ip != bcast;
}

bool adminwin_ipv4_from_mapped(const uint8_t v6[16], uint32_t *ipv4)
{
    if (v6 == NULL || ipv4 == NULL) {
        return false;
    }
    for (size_t i = 0U; i < 10U; i++) {
        if (v6[i] != 0U) {
            return false;
        }
    }
    if (v6[10] != 0xFFU || v6[11] != 0xFFU) {
        return false;
    }
    *ipv4 = ((uint32_t)v6[12] << 24) | ((uint32_t)v6[13] << 16) |
            ((uint32_t)v6[14] << 8) | (uint32_t)v6[15];
    return true;
}

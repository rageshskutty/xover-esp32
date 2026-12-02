#ifndef ADMIN_WINDOW_H
#define ADMIN_WINDOW_H

/*
 * Admin window state machine (ADR 0014 section 6 P3, ADR 0021).
 * Pure C, no ESP-IDF includes: the ESP-IDF glue (adminwin_idf.c) feeds it
 * button samples, Wi-Fi station events and auth/commit events, and applies
 * its outputs (AP on/off, LED pattern, mute request).
 *
 * Time is a free-running millisecond counter; all comparisons use unsigned
 * differences, so a uint32_t wrap is harmless. Not thread safe: one owner
 * task (core 0) calls every function.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ADMINWIN_HOLD_MS            5000U   /* XOVER_ADMIN_HOLD_MS, ADR 0014 P3 */
#define ADMINWIN_WINDOW_MS          300000U /* XOVER_ADMIN_WINDOW_S = 300, ADR 0014 P3 */
#define ADMINWIN_CONNECT_DEFAULT_MS 120000U /* Kconfig XOVER_ADMIN_CONNECT_TIMEOUT_S default, ADR 0021 */
#define ADMINWIN_MAX_AUTH_FAIL      5U      /* ADR 0014 P3 */
#define ADMINWIN_AUTH_RETRY_MS      1000U   /* one failed attempt per second, ADR 0014 P3 */

/* LED patterns (ADR 0021): period and on-time in ms. */
#define ADMINWIN_LED_FAST_PERIOD_MS 200U    /* 5 Hz, 50 % duty: waiting for a station */
#define ADMINWIN_LED_FAST_ON_MS     100U
#define ADMINWIN_LED_SLOW_PERIOD_MS 1000U   /* 1 Hz, 50 % duty: station connected */
#define ADMINWIN_LED_SLOW_ON_MS     500U

typedef enum {
    ADMINWIN_OK = 0,
    ADMINWIN_E_PARAM,    /* NULL or out-of-range argument */
    ADMINWIN_E_STATE     /* event not allowed in the current state */
} adminwin_err_t;

typedef enum {
    ADMINWIN_CLOSED = 0,
    ADMINWIN_WAIT_STATION, /* window open, AP up, no admin station associated */
    ADMINWIN_CONNECTED     /* window open, an admin station is associated */
} adminwin_state_t;

typedef enum {
    ADMINWIN_LED_OFF = 0,
    ADMINWIN_LED_FAST,
    ADMINWIN_LED_SLOW
} adminwin_led_t;

typedef enum {
    ADMINWIN_REASON_NONE = 0,
    ADMINWIN_REASON_COMMIT,          /* single use: first successful commit */
    ADMINWIN_REASON_WINDOW_TIMEOUT,  /* total window length elapsed */
    ADMINWIN_REASON_CONNECT_TIMEOUT, /* no station associated in time */
    ADMINWIN_REASON_SECOND_HOLD,     /* button held again while open */
    ADMINWIN_REASON_AUTH_FAIL,       /* ADMINWIN_MAX_AUTH_FAIL failures */
    ADMINWIN_REASON_AP_FAIL          /* the glue could not start the AP */
} adminwin_reason_t;

typedef enum {
    ADMINWIN_ARM_NONE = 0,
    ADMINWIN_ARM_BUTTON,
    ADMINWIN_ARM_SERIAL
} adminwin_arm_src_t;

typedef struct {
    uint32_t hold_ms;            /* >= 1 */
    uint32_t window_ms;          /* >= 1 */
    uint32_t connect_timeout_ms; /* >= 1, <= window_ms */
    uint32_t max_auth_fail;      /* >= 1 */
} adminwin_cfg_t;

/* Opaque to callers; fields are documented in admin_window.c. */
typedef struct {
    adminwin_cfg_t cfg;
    adminwin_state_t state;
    adminwin_reason_t last_reason;
    adminwin_arm_src_t arm_src;
    bool boot_finished;
    bool btn_down;          /* last sample was pressed */
    bool btn_armed;         /* press began after boot finished, not yet acted on */
    uint32_t btn_since_ms;  /* time of the press edge */
    uint32_t open_ms;       /* window opened */
    uint32_t wait_since_ms; /* start of the current wait for a station */
    uint32_t auth_fails;
    bool auth_fail_seen;
    uint32_t last_fail_ms;
    uint32_t generation;    /* increments on every open and close */
} adminwin_t;

/* The ADR 0014 constants with the given connect timeout (ms). */
adminwin_cfg_t adminwin_default_cfg(uint32_t connect_timeout_ms);

/* Starts CLOSED, boot not finished, button released. */
adminwin_err_t adminwin_init(adminwin_t *aw, const adminwin_cfg_t *cfg);

/* Boot has finished: button presses that begin from now on count. */
void adminwin_boot_finished(adminwin_t *aw, uint32_t now_ms);

/*
 * One button sample (pressed = active level). A press that began before boot
 * finished is ignored until it is released. A continuous press of hold_ms
 * opens a closed window or closes an open one (SECOND_HOLD); it acts once per
 * press. Releasing earlier does nothing. Also runs the timeouts.
 */
void adminwin_button(adminwin_t *aw, bool pressed, uint32_t now_ms);

/* USB serial arm command (ADR 0014 P3). E_STATE before boot or while open. */
adminwin_err_t adminwin_serial_arm(adminwin_t *aw, uint32_t now_ms);

/* Wi-Fi AP events from the glue. Ignored while closed. */
void adminwin_station(adminwin_t *aw, bool associated, uint32_t now_ms);

/* The glue could not start the AP (missing secret, driver error): close. */
void adminwin_ap_failed(adminwin_t *aw, uint32_t now_ms);

/* True if an admin request may be checked now (window open, rate limit). */
bool adminwin_auth_allowed(const adminwin_t *aw, uint32_t now_ms);

/* A failed authentication. The max_auth_fail-th failure closes the window. */
adminwin_err_t adminwin_auth_fail(adminwin_t *aw, uint32_t now_ms);

/* A successful commit inside the window: closes it (single use). */
adminwin_err_t adminwin_commit(adminwin_t *aw, uint32_t now_ms);

/* Runs the window and connect timeouts. Call at least every 100 ms. */
void adminwin_tick(adminwin_t *aw, uint32_t now_ms);

/* Outputs. */
adminwin_state_t adminwin_state(const adminwin_t *aw);
bool adminwin_is_open(const adminwin_t *aw);
bool adminwin_ap_on(const adminwin_t *aw);
bool adminwin_mute_required(const adminwin_t *aw); /* true while open (S4) */
adminwin_led_t adminwin_led(const adminwin_t *aw);
adminwin_reason_t adminwin_last_reason(const adminwin_t *aw);
adminwin_arm_src_t adminwin_arm_source(const adminwin_t *aw);
uint32_t adminwin_generation(const adminwin_t *aw);
const char *adminwin_reason_str(adminwin_reason_t r);

/* LED level (true = lit) of a pattern at a time since the pattern started. */
bool adminwin_led_level(adminwin_led_t pattern, uint32_t elapsed_ms);

/*
 * Constant-time secret comparison (X2) for the upload token: 1 if both
 * lengths are equal, in 1..max_len, and all bytes match; 0 otherwise. The
 * run time depends only on max_len.
 */
int adminwin_secret_equal(const uint8_t *expected, size_t expected_len,
                          const uint8_t *provided, size_t provided_len,
                          size_t max_len);

/* ---- Admin access point helpers (ADR 0021, maintainer decision 2026-12-03 03:40) ---- */

#define ADMINWIN_SSID_PREFIX   "xover-admin-"
#define ADMINWIN_SSID_MAX      32U  /* 802.11 SSID length */
/* Prefix + 4 hex digits + NUL. */
#define ADMINWIN_SSID_DEFAULT_BUF (sizeof(ADMINWIN_SSID_PREFIX) + 4U)

/*
 * Default SSID "xover-admin-XXXX": XXXX = the last two bytes of the soft-AP
 * MAC in upper-case hex. Returns the length written (without NUL), or 0 if
 * an argument is NULL or cap < ADMINWIN_SSID_DEFAULT_BUF.
 */
size_t adminwin_default_ssid(const uint8_t mac[6], char *out, size_t cap);

/*
 * IPv4 addresses below are host-order uint32_t (a.b.c.d = a<<24 | ... | d).
 * True only for a request that arrived on the admin AP interface from a
 * client of that AP: the local (server) address equals the AP address, the
 * peer is in the AP subnet, and the peer is neither the AP address itself
 * nor the subnet's network or broadcast address. A zero AP address or a
 * netmask that is not contiguous gives false. Any other interface (station,
 * LAN) is refused, so the admin page is never served there.
 */
bool adminwin_request_on_admin_ap(uint32_t local_ip, uint32_t peer_ip,
                                  uint32_t ap_ip, uint32_t ap_netmask);

/*
 * Extracts the IPv4 address (host order) of an IPv4-mapped IPv6 address
 * (::ffff:a.b.c.d, 16 bytes in network order). Returns false for any other
 * IPv6 address, which the admin routes refuse.
 */
bool adminwin_ipv4_from_mapped(const uint8_t v6[16], uint32_t *ipv4);

#endif /* ADMIN_WINDOW_H */

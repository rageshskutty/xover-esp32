/* PROT-STORE: admin window state machine (ADR 0014 P3, ADR 0022). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "admin_window.h"

static int g_fail;

#define CHECK(cond) do { if (!(cond)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define CONNECT_MS 120000U
#define STEP_MS    10U    /* button poll period used by the glue */

static void fresh(adminwin_t *aw)
{
    const adminwin_cfg_t cfg = adminwin_default_cfg(CONNECT_MS);
    CHECK(adminwin_init(aw, &cfg) == ADMINWIN_OK);
}

/* Samples the button every STEP_MS from t0 (inclusive) to t1 (exclusive). */
static void hold(adminwin_t *aw, bool pressed, uint32_t t0, uint32_t t1)
{
    for (uint32_t t = t0; t < t1; t += STEP_MS) {
        adminwin_button(aw, pressed, t);
    }
}

/* Boot finished at t, button released, then a full hold opens the window. */
static uint32_t open_by_button(adminwin_t *aw, uint32_t t)
{
    adminwin_button(aw, false, t);
    adminwin_boot_finished(aw, t);
    hold(aw, true, t + 100U, t + 100U + ADMINWIN_HOLD_MS + STEP_MS);
    adminwin_button(aw, false, t + 200U + ADMINWIN_HOLD_MS);
    return t + 200U + ADMINWIN_HOLD_MS;
}

static void test_cfg(void)
{
    adminwin_t aw;
    adminwin_cfg_t cfg = adminwin_default_cfg(CONNECT_MS);
    CHECK(cfg.hold_ms == 5000U);
    CHECK(cfg.window_ms == 300000U);
    CHECK(cfg.max_auth_fail == 5U);
    CHECK(adminwin_init(NULL, &cfg) == ADMINWIN_E_PARAM);
    CHECK(adminwin_init(&aw, NULL) == ADMINWIN_E_PARAM);
    cfg.connect_timeout_ms = cfg.window_ms + 1U;
    CHECK(adminwin_init(&aw, &cfg) == ADMINWIN_E_PARAM);
    cfg = adminwin_default_cfg(0U);
    CHECK(adminwin_init(&aw, &cfg) == ADMINWIN_E_PARAM);
    cfg = adminwin_default_cfg(CONNECT_MS);
    cfg.hold_ms = 0U;
    CHECK(adminwin_init(&aw, &cfg) == ADMINWIN_E_PARAM);
    cfg = adminwin_default_cfg(CONNECT_MS);
    cfg.max_auth_fail = 0U;
    CHECK(adminwin_init(&aw, &cfg) == ADMINWIN_E_PARAM);

    fresh(&aw);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(!adminwin_ap_on(&aw));
    CHECK(!adminwin_mute_required(&aw));
    CHECK(adminwin_led(&aw) == ADMINWIN_LED_OFF);
    CHECK(adminwin_state(NULL) == ADMINWIN_CLOSED);
}

static void test_full_hold_opens(void)
{
    adminwin_t aw;
    fresh(&aw);
    adminwin_button(&aw, false, 0U);
    adminwin_boot_finished(&aw, 0U);
    /* Pressed from t=1000; 4999 ms later still closed, at 5000 ms open. */
    hold(&aw, true, 1000U, 1000U + ADMINWIN_HOLD_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    adminwin_button(&aw, true, 1000U + ADMINWIN_HOLD_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    CHECK(adminwin_arm_source(&aw) == ADMINWIN_ARM_BUTTON);
    CHECK(adminwin_ap_on(&aw));
    CHECK(adminwin_mute_required(&aw));
    CHECK(adminwin_led(&aw) == ADMINWIN_LED_FAST);
    /* Keeping the button down does not close it again (one action per press). */
    hold(&aw, true, 1000U + ADMINWIN_HOLD_MS, 1000U + 3U * ADMINWIN_HOLD_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
}

static void test_early_release_aborts(void)
{
    adminwin_t aw;
    fresh(&aw);
    adminwin_button(&aw, false, 0U);
    adminwin_boot_finished(&aw, 0U);
    hold(&aw, true, 100U, 100U + ADMINWIN_HOLD_MS - STEP_MS); /* 4990 ms */
    adminwin_button(&aw, false, 100U + ADMINWIN_HOLD_MS - STEP_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    /* The next press starts a fresh 5 s count. */
    hold(&aw, true, 6000U, 6000U + ADMINWIN_HOLD_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    adminwin_button(&aw, true, 6000U + ADMINWIN_HOLD_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    /* A glitch (one released sample) restarts the count. */
    fresh(&aw);
    adminwin_button(&aw, false, 0U);
    adminwin_boot_finished(&aw, 0U);
    hold(&aw, true, 100U, 3100U);
    adminwin_button(&aw, false, 3100U);
    hold(&aw, true, 3110U, 5200U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
}

static void test_hold_before_boot_ignored(void)
{
    adminwin_t aw;
    /* Pressed during boot, kept pressed long after boot finished. */
    fresh(&aw);
    adminwin_button(&aw, true, 0U);
    hold(&aw, true, 10U, 2000U);
    adminwin_boot_finished(&aw, 2000U);
    hold(&aw, true, 2000U, 30000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    /* After a release, a new full hold counts. */
    adminwin_button(&aw, false, 30000U);
    hold(&aw, true, 30010U, 30020U + ADMINWIN_HOLD_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);

    /* No sample before boot: init treats the button as held until released. */
    fresh(&aw);
    adminwin_boot_finished(&aw, 0U);
    hold(&aw, true, 0U, 20000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);

    /* Released before boot, pressed before boot finished, held across it. */
    fresh(&aw);
    adminwin_button(&aw, false, 0U);
    hold(&aw, true, 100U, 1000U);
    adminwin_boot_finished(&aw, 1000U);
    hold(&aw, true, 1000U, 20000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
}

static void test_serial_arm(void)
{
    adminwin_t aw;
    fresh(&aw);
    CHECK(adminwin_serial_arm(&aw, 0U) == ADMINWIN_E_STATE); /* before boot */
    adminwin_boot_finished(&aw, 10U);
    CHECK(adminwin_serial_arm(&aw, 20U) == ADMINWIN_OK);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    CHECK(adminwin_arm_source(&aw) == ADMINWIN_ARM_SERIAL);
    CHECK(adminwin_serial_arm(&aw, 30U) == ADMINWIN_E_STATE); /* already open */
    CHECK(adminwin_serial_arm(NULL, 30U) == ADMINWIN_E_PARAM);
}

static void test_connect_timeout(void)
{
    adminwin_t aw;
    fresh(&aw);
    const uint32_t t0 = open_by_button(&aw, 0U);
    const uint32_t opened = 100U + ADMINWIN_HOLD_MS;
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    adminwin_tick(&aw, opened + CONNECT_MS - 1U);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    adminwin_tick(&aw, opened + CONNECT_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_CONNECT_TIMEOUT);
    CHECK(!adminwin_ap_on(&aw));
    CHECK(!adminwin_mute_required(&aw));
    CHECK(adminwin_led(&aw) == ADMINWIN_LED_OFF);
    (void)t0;

    /* A station that associates in time stops the connect timer. */
    fresh(&aw);
    (void)open_by_button(&aw, 0U);
    adminwin_station(&aw, true, opened + CONNECT_MS - 1U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CONNECTED);
    CHECK(adminwin_led(&aw) == ADMINWIN_LED_SLOW);
    adminwin_tick(&aw, opened + CONNECT_MS + 1000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CONNECTED);
    /* The station leaves: a new connect wait starts from that moment. */
    const uint32_t left = opened + CONNECT_MS + 2000U;
    adminwin_station(&aw, false, left);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    CHECK(adminwin_led(&aw) == ADMINWIN_LED_FAST);
    adminwin_tick(&aw, left + CONNECT_MS - 1U);
    CHECK(adminwin_state(&aw) == ADMINWIN_WAIT_STATION);
    adminwin_tick(&aw, left + CONNECT_MS);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_CONNECT_TIMEOUT);
    /* Station events while closed do nothing. */
    adminwin_station(&aw, true, left + CONNECT_MS + 1U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
}

static void test_window_timeout(void)
{
    adminwin_t aw;
    fresh(&aw);
    CHECK(adminwin_serial_arm(&aw, 0U) == ADMINWIN_E_STATE);
    adminwin_button(&aw, false, 0U);
    adminwin_boot_finished(&aw, 0U);
    CHECK(adminwin_serial_arm(&aw, 1000U) == ADMINWIN_OK);
    adminwin_station(&aw, true, 2000U);
    adminwin_tick(&aw, 1000U + ADMINWIN_WINDOW_MS - 1U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CONNECTED);
    CHECK(adminwin_auth_allowed(&aw, 1000U + ADMINWIN_WINDOW_MS - 1U));
    /* At exactly 5 min an auth check is refused even before the tick. */
    CHECK(!adminwin_auth_allowed(&aw, 1000U + ADMINWIN_WINDOW_MS));
    adminwin_tick(&aw, 1000U + ADMINWIN_WINDOW_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_WINDOW_TIMEOUT);
    /* A commit after the timeout is refused (the timeout wins). */
    CHECK(adminwin_commit(&aw, 1000U + ADMINWIN_WINDOW_MS + 1U) == ADMINWIN_E_STATE);

    /* Timer arithmetic survives a uint32_t wrap. */
    fresh(&aw);
    adminwin_button(&aw, false, 0U);
    adminwin_boot_finished(&aw, 0U);
    const uint32_t near = UINT32_MAX - 1000U;
    CHECK(adminwin_serial_arm(&aw, near) == ADMINWIN_OK);
    adminwin_station(&aw, true, near + 10U);
    adminwin_tick(&aw, near + ADMINWIN_WINDOW_MS - 1U); /* wrapped */
    CHECK(adminwin_state(&aw) == ADMINWIN_CONNECTED);
    adminwin_tick(&aw, near + ADMINWIN_WINDOW_MS);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_WINDOW_TIMEOUT);
}

static void test_auth_failures(void)
{
    adminwin_t aw;
    fresh(&aw);
    CHECK(adminwin_auth_fail(&aw, 0U) == ADMINWIN_E_STATE); /* closed */
    CHECK(!adminwin_auth_allowed(&aw, 0U));
    (void)open_by_button(&aw, 0U);
    adminwin_station(&aw, true, 6000U);
    uint32_t t = 7000U;
    for (uint32_t i = 1U; i < ADMINWIN_MAX_AUTH_FAIL; i++) {
        CHECK(adminwin_auth_allowed(&aw, t));
        CHECK(adminwin_auth_fail(&aw, t) == ADMINWIN_OK);
        CHECK(adminwin_is_open(&aw));
        /* Rate limit: one attempt per second. */
        CHECK(!adminwin_auth_allowed(&aw, t + ADMINWIN_AUTH_RETRY_MS - 1U));
        t += ADMINWIN_AUTH_RETRY_MS;
    }
    CHECK(adminwin_auth_allowed(&aw, t));
    CHECK(adminwin_auth_fail(&aw, t) == ADMINWIN_OK); /* fifth */
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_AUTH_FAIL);
    CHECK(!adminwin_auth_allowed(&aw, t + 5000U));
    CHECK(adminwin_auth_fail(&aw, t + 5000U) == ADMINWIN_E_STATE);

    /* A new window starts with a fresh failure count. */
    adminwin_button(&aw, false, t + 6000U);
    CHECK(adminwin_serial_arm(&aw, t + 7000U) == ADMINWIN_OK);
    for (uint32_t i = 1U; i < ADMINWIN_MAX_AUTH_FAIL; i++) {
        CHECK(adminwin_auth_fail(&aw, t + 7000U + i * ADMINWIN_AUTH_RETRY_MS) == ADMINWIN_OK);
    }
    CHECK(adminwin_is_open(&aw));
}

static void test_single_use(void)
{
    adminwin_t aw;
    fresh(&aw);
    CHECK(adminwin_commit(&aw, 0U) == ADMINWIN_E_STATE); /* closed: no commit */
    (void)open_by_button(&aw, 0U);
    adminwin_station(&aw, true, 6000U);
    const uint32_t gen = adminwin_generation(&aw);
    CHECK(adminwin_commit(&aw, 7000U) == ADMINWIN_OK);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_COMMIT);
    CHECK(adminwin_generation(&aw) == gen + 1U);
    CHECK(!adminwin_ap_on(&aw));
    CHECK(!adminwin_mute_required(&aw));
    /* Second commit is refused; nothing reopens it except a new arm. */
    CHECK(adminwin_commit(&aw, 7001U) == ADMINWIN_E_STATE);
    CHECK(!adminwin_auth_allowed(&aw, 9000U));
    adminwin_station(&aw, true, 9000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_commit(NULL, 0U) == ADMINWIN_E_PARAM);
    CHECK(adminwin_auth_fail(NULL, 0U) == ADMINWIN_E_PARAM);
}

static void test_second_hold_closes(void)
{
    adminwin_t aw;
    fresh(&aw);
    const uint32_t t = open_by_button(&aw, 0U);
    adminwin_station(&aw, true, t + 10U);
    /* A short press does nothing. */
    hold(&aw, true, t + 1000U, t + 3000U);
    adminwin_button(&aw, false, t + 3000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CONNECTED);
    /* A full second hold closes. */
    hold(&aw, true, t + 4000U, t + 4000U + ADMINWIN_HOLD_MS + STEP_MS);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_SECOND_HOLD);
    /* Holding on does not reopen it. */
    hold(&aw, true, t + 4000U + ADMINWIN_HOLD_MS + STEP_MS, t + 30000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
}

static void test_ap_failed(void)
{
    adminwin_t aw;
    fresh(&aw);
    adminwin_ap_failed(&aw, 0U); /* closed: no-op */
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_NONE);
    (void)open_by_button(&aw, 0U);
    adminwin_ap_failed(&aw, 6000U);
    CHECK(adminwin_state(&aw) == ADMINWIN_CLOSED);
    CHECK(adminwin_last_reason(&aw) == ADMINWIN_REASON_AP_FAIL);
    CHECK(!adminwin_mute_required(&aw));
}

static void test_led_levels(void)
{
    CHECK(!adminwin_led_level(ADMINWIN_LED_OFF, 0U));
    CHECK(!adminwin_led_level(ADMINWIN_LED_OFF, 50U));
    CHECK(adminwin_led_level(ADMINWIN_LED_FAST, 0U));
    CHECK(adminwin_led_level(ADMINWIN_LED_FAST, 99U));
    CHECK(!adminwin_led_level(ADMINWIN_LED_FAST, 100U));
    CHECK(!adminwin_led_level(ADMINWIN_LED_FAST, 199U));
    CHECK(adminwin_led_level(ADMINWIN_LED_FAST, 200U));
    CHECK(adminwin_led_level(ADMINWIN_LED_SLOW, 0U));
    CHECK(adminwin_led_level(ADMINWIN_LED_SLOW, 499U));
    CHECK(!adminwin_led_level(ADMINWIN_LED_SLOW, 500U));
    CHECK(!adminwin_led_level(ADMINWIN_LED_SLOW, 999U));
    CHECK(adminwin_led_level(ADMINWIN_LED_SLOW, 1000U));
    /* Duty cycle over one second: fast 50 %, slow 50 %, distinct periods. */
    uint32_t fast_on = 0U, slow_on = 0U, fast_edges = 0U, slow_edges = 0U;
    bool pf = false, ps = false;
    for (uint32_t ms = 0U; ms < 1000U; ms++) {
        const bool f = adminwin_led_level(ADMINWIN_LED_FAST, ms);
        const bool s = adminwin_led_level(ADMINWIN_LED_SLOW, ms);
        fast_on += f ? 1U : 0U;
        slow_on += s ? 1U : 0U;
        fast_edges += (f && !pf) ? 1U : 0U;
        slow_edges += (s && !ps) ? 1U : 0U;
        pf = f;
        ps = s;
    }
    CHECK(fast_on == 500U);
    CHECK(slow_on == 500U);
    CHECK(fast_edges == 5U);
    CHECK(slow_edges == 1U);
}

static void test_reason_str(void)
{
    CHECK(strcmp(adminwin_reason_str(ADMINWIN_REASON_COMMIT), "commit") == 0);
    CHECK(strcmp(adminwin_reason_str(ADMINWIN_REASON_CONNECT_TIMEOUT), "connect_timeout") == 0);
    CHECK(strcmp(adminwin_reason_str(ADMINWIN_REASON_AUTH_FAIL), "auth_fail") == 0);
    CHECK(strcmp(adminwin_reason_str((adminwin_reason_t)99), "unknown") == 0);
}

static void test_secret_equal(void)
{
    uint8_t a[64], b[64];
    for (size_t i = 0U; i < sizeof(a); i++) {
        a[i] = (uint8_t)(i * 7U + 1U);
        b[i] = a[i];
    }
    CHECK(adminwin_secret_equal(a, 32U, b, 32U, 64U) == 1);
    CHECK(adminwin_secret_equal(a, 64U, b, 64U, 64U) == 1);
    CHECK(adminwin_secret_equal(a, 32U, b, 31U, 64U) == 0); /* prefix */
    CHECK(adminwin_secret_equal(a, 31U, b, 32U, 64U) == 0);
    b[0] ^= 1U;
    CHECK(adminwin_secret_equal(a, 32U, b, 32U, 64U) == 0);
    b[0] ^= 1U;
    b[31] ^= 0x80U;
    CHECK(adminwin_secret_equal(a, 32U, b, 32U, 64U) == 0);
    b[31] ^= 0x80U;
    b[40] ^= 1U; /* beyond the length: not compared */
    CHECK(adminwin_secret_equal(a, 32U, b, 32U, 64U) == 1);
    CHECK(adminwin_secret_equal(a, 0U, b, 0U, 64U) == 0);    /* empty never matches */
    CHECK(adminwin_secret_equal(a, 65U, b, 65U, 64U) == 0);  /* above max */
    CHECK(adminwin_secret_equal(NULL, 8U, b, 8U, 64U) == 0);
    CHECK(adminwin_secret_equal(a, 8U, NULL, 8U, 64U) == 0);
    CHECK(adminwin_secret_equal(a, 8U, b, 8U, 0U) == 0);
}

#define IP4(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
                         ((uint32_t)(c) << 8) | (uint32_t)(d))

static void test_default_ssid(void)
{
    const uint8_t mac[6] = { 0x24U, 0x0AU, 0xC4U, 0x12U, 0x0BU, 0xEFU };
    char buf[ADMINWIN_SSID_DEFAULT_BUF];
    CHECK(adminwin_default_ssid(mac, buf, sizeof(buf)) == 16U);
    CHECK(strcmp(buf, "xover-admin-0BEF") == 0);
    const uint8_t zero[6] = { 0U, 0U, 0U, 0U, 0U, 0U };
    CHECK(adminwin_default_ssid(zero, buf, sizeof(buf)) == 16U);
    CHECK(strcmp(buf, "xover-admin-0000") == 0);
    CHECK(adminwin_default_ssid(mac, buf, sizeof(buf) - 1U) == 0U);
    CHECK(adminwin_default_ssid(NULL, buf, sizeof(buf)) == 0U);
    CHECK(adminwin_default_ssid(mac, NULL, sizeof(buf)) == 0U);
    CHECK(sizeof(buf) - 1U <= ADMINWIN_SSID_MAX);
}

static void test_request_on_admin_ap(void)
{
    const uint32_t ap = IP4(192, 168, 4, 1), mask = IP4(255, 255, 255, 0);
    /* A client of the admin AP talking to the AP address. */
    CHECK(adminwin_request_on_admin_ap(ap, IP4(192, 168, 4, 2), ap, mask));
    CHECK(adminwin_request_on_admin_ap(ap, IP4(192, 168, 4, 254), ap, mask));
    /* Arrived on another interface (station/LAN address): refused. */
    CHECK(!adminwin_request_on_admin_ap(IP4(10, 0, 0, 7), IP4(10, 0, 0, 5), ap, mask));
    CHECK(!adminwin_request_on_admin_ap(IP4(10, 0, 0, 7), IP4(192, 168, 4, 2), ap, mask));
    /* Right local address but a peer outside the AP subnet (routed/spoofed). */
    CHECK(!adminwin_request_on_admin_ap(ap, IP4(192, 168, 5, 2), ap, mask));
    CHECK(!adminwin_request_on_admin_ap(ap, IP4(10, 0, 0, 5), ap, mask));
    /* Peer is the AP itself, the network or the broadcast address. */
    CHECK(!adminwin_request_on_admin_ap(ap, ap, ap, mask));
    CHECK(!adminwin_request_on_admin_ap(ap, IP4(192, 168, 4, 0), ap, mask));
    CHECK(!adminwin_request_on_admin_ap(ap, IP4(192, 168, 4, 255), ap, mask));
    /* Loopback is not an AP client. */
    CHECK(!adminwin_request_on_admin_ap(IP4(127, 0, 0, 1), IP4(127, 0, 0, 1), ap, mask));
    /* AP not up (0.0.0.0) or a bad netmask: refused. */
    CHECK(!adminwin_request_on_admin_ap(0U, IP4(192, 168, 4, 2), 0U, mask));
    CHECK(!adminwin_request_on_admin_ap(ap, IP4(192, 168, 4, 2), ap, 0U));
    CHECK(!adminwin_request_on_admin_ap(ap, IP4(192, 168, 4, 2), ap, IP4(255, 0, 255, 0)));
    /* /30 subnet edge. */
    const uint32_t m30 = IP4(255, 255, 255, 252);
    CHECK(adminwin_request_on_admin_ap(IP4(10, 1, 1, 1), IP4(10, 1, 1, 2), IP4(10, 1, 1, 1), m30));
    CHECK(!adminwin_request_on_admin_ap(IP4(10, 1, 1, 1), IP4(10, 1, 1, 3), IP4(10, 1, 1, 1), m30));
}

static void test_ipv4_mapped(void)
{
    uint8_t v6[16] = { 0 };
    uint32_t ip = 0U;
    v6[10] = 0xFFU; v6[11] = 0xFFU;
    v6[12] = 192U; v6[13] = 168U; v6[14] = 4U; v6[15] = 2U;
    CHECK(adminwin_ipv4_from_mapped(v6, &ip));
    CHECK(ip == IP4(192, 168, 4, 2));
    v6[0] = 0xFEU; v6[1] = 0x80U; /* link-local fe80::... */
    CHECK(!adminwin_ipv4_from_mapped(v6, &ip));
    v6[0] = 0U; v6[1] = 0U; v6[11] = 0U; /* ::0:a.b.c.d (deprecated compat) */
    CHECK(!adminwin_ipv4_from_mapped(v6, &ip));
    CHECK(!adminwin_ipv4_from_mapped(NULL, &ip));
    CHECK(!adminwin_ipv4_from_mapped(v6, NULL));
}

int main(void)
{
    test_cfg();
    test_full_hold_opens();
    test_early_release_aborts();
    test_hold_before_boot_ignored();
    test_serial_arm();
    test_connect_timeout();
    test_window_timeout();
    test_auth_failures();
    test_single_use();
    test_second_hold_closes();
    test_ap_failed();
    test_led_levels();
    test_reason_str();
    test_secret_equal();
    test_default_ssid();
    test_request_on_admin_ap();
    test_ipv4_mapped();
    if (g_fail != 0) {
        printf("test_admin_window: %d failure(s)\n", g_fail);
        return 1;
    }
    puts("PASS: admin window state machine");
    return 0;
}

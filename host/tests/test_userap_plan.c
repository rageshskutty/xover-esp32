/* V2-06 USER-AP host test: hand-over state machine of the single soft-AP, passphrase and SSID rules
 * (ADR 0028 decision 4, ADR 0022). */
#include <stdio.h>
#include <string.h>
#include "admin_window.h"
#include "userap_plan.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

typedef struct {
    userap_hand_t h;
    bool user_radio;    /* the user AP is really up */
    bool admin_radio;   /* the admin AP is really up */
    bool portal_radio;  /* the setup network is really up (ADR 0034) */
    bool both_seen;     /* two of the three were ever up together */
    unsigned starts, stops;
    bool fail_start;
} sim_t;

/* Runs the plan to rest, like xouserap_idf.c does. */
static void drain(sim_t *s)
{
    for (unsigned guard = 0U; guard < 8U; guard++) {
        const userap_act_t a = userap_hand_next(&s->h);
        if (a == USERAP_ACT_NONE) {
            return;
        }
        if (a == USERAP_ACT_STOP_USER) {
            s->user_radio = false;
            s->stops++;
            userap_hand_done(&s->h, a, true);
        } else if (a == USERAP_ACT_STOP_PORTAL) {
            s->portal_radio = false;
            userap_hand_done(&s->h, a, true);
        } else if (a == USERAP_ACT_START_PORTAL) {
            const bool ok = !s->fail_start;
            s->portal_radio = ok;
            userap_hand_done(&s->h, a, ok);
        } else {
            const bool ok = !s->fail_start;
            s->user_radio = ok;
            s->starts++;
            userap_hand_done(&s->h, a, ok);
        }
        s->both_seen = s->both_seen || (s->user_radio && s->admin_radio) ||
                       (s->user_radio && s->portal_radio) || (s->portal_radio && s->admin_radio);
    }
}

static void window_open(sim_t *s)
{
    userap_hand_event(&s->h, USERAP_EV_WINDOW_OPEN);
    drain(s);
    if (userap_hand_admin_ap_allowed(&s->h)) {   /* adminwin starts its AP only if this holds */
        s->admin_radio = true;
    }
    s->both_seen = s->both_seen || (s->user_radio && s->admin_radio) || (s->portal_radio && s->admin_radio);
}

static void window_close(sim_t *s)
{
    s->admin_radio = false;                      /* adminwin stops its AP first, then calls the hook */
    userap_hand_event(&s->h, USERAP_EV_WINDOW_CLOSED);
    drain(s);
}

static void sim_init(sim_t *s, bool enabled)
{
    (void)memset(s, 0, sizeof *s);
    userap_hand_init(&s->h, enabled);
    drain(s);
}

static int test_boot_and_toggle(void)
{
    sim_t s;
    sim_init(&s, true);
    CHECK(s.user_radio && s.starts == 1U);
    userap_hand_event(&s.h, USERAP_EV_DISABLE);
    drain(&s);
    CHECK(!s.user_radio);
    drain(&s);
    CHECK(s.starts == 1U && s.stops == 1U);     /* idle: no further action */
    userap_hand_event(&s.h, USERAP_EV_ENABLE);
    drain(&s);
    CHECK(s.user_radio);
    sim_init(&s, false);
    CHECK(!s.user_radio && s.starts == 0U);
    return 0;
}

static int test_never_both(void)
{
    sim_t s;
    sim_init(&s, true);
    window_open(&s);
    CHECK(!s.user_radio && s.admin_radio && !s.both_seen);
    window_close(&s);
    CHECK(s.user_radio && !s.admin_radio && !s.both_seen);
    /* turned on while the window is open: waits for the close */
    sim_init(&s, false);
    window_open(&s);
    userap_hand_event(&s.h, USERAP_EV_ENABLE);
    drain(&s);
    CHECK(!s.user_radio && s.admin_radio);
    window_close(&s);
    CHECK(s.user_radio && !s.both_seen);
    /* turned off while the window is open: stays off after the close */
    sim_init(&s, true);
    window_open(&s);
    userap_hand_event(&s.h, USERAP_EV_DISABLE);
    window_close(&s);
    CHECK(!s.user_radio);
    /* a repeated close is harmless */
    sim_init(&s, true);
    window_open(&s);
    window_close(&s);
    window_close(&s);
    CHECK(s.user_radio && s.starts == 2U);
    return 0;
}

static int test_back_after_every_close_reason(void)
{
    static const adminwin_reason_t reasons[] = {
        ADMINWIN_REASON_COMMIT, ADMINWIN_REASON_WINDOW_TIMEOUT, ADMINWIN_REASON_CONNECT_TIMEOUT,
        ADMINWIN_REASON_SECOND_HOLD, ADMINWIN_REASON_AUTH_FAIL, ADMINWIN_REASON_AP_FAIL };
    for (size_t i = 0U; i < sizeof reasons / sizeof reasons[0]; i++) {
        sim_t s;
        sim_init(&s, true);
        window_open(&s);
        if (reasons[i] == ADMINWIN_REASON_AP_FAIL) {
            s.admin_radio = false;    /* the admin AP never came up: adminwin still runs the close path */
        }
        window_close(&s);             /* the close path is reason-agnostic: every reason ends here */
        CHECK(s.user_radio && !s.admin_radio && !s.both_seen);
        CHECK(strlen(adminwin_reason_str(reasons[i])) > 0U);
    }
    return 0;
}

static int test_start_failure(void)
{
    sim_t s;
    sim_init(&s, true);
    window_open(&s);
    s.fail_start = true;
    window_close(&s);
    CHECK(!s.user_radio && !s.admin_radio && !s.h.user_up);
    s.fail_start = false;
    userap_hand_event(&s.h, USERAP_EV_ENABLE);     /* a later enable retries */
    drain(&s);
    CHECK(s.user_radio);
    return 0;
}

static int test_exhaustive_sequences(void)
{
    /* every sequence of 6 events from {open, close, enable, disable}: the radios are never both up */
    static const userap_ev_t evs[] = { USERAP_EV_WINDOW_OPEN, USERAP_EV_WINDOW_CLOSED, USERAP_EV_ENABLE,
                                       USERAP_EV_DISABLE };
    for (unsigned code = 0U; code < 8192U; code++) {
        sim_t s;
        unsigned c = code >> 1U;
        sim_init(&s, (code & 1U) != 0U);
        for (unsigned k = 0U; k < 6U; k++) {
            const userap_ev_t e = evs[c & 3U];
            c >>= 2U;
            if (e == USERAP_EV_WINDOW_OPEN) {
                window_open(&s);
            } else if (e == USERAP_EV_WINDOW_CLOSED) {
                window_close(&s);
            } else {
                userap_hand_event(&s.h, e);
                drain(&s);
            }
            CHECK(!s.both_seen);
        }
        window_close(&s);
        CHECK(s.user_radio == s.h.enabled);   /* back after the last close */
    }
    return 0;
}

static void ev(sim_t *s, userap_ev_t e)
{
    userap_hand_event(&s->h, e);
    drain(s);
}

/* ADR 0034: the setup network replaces the user AP and gives way to the admin window. */
/* V2-27: with the default, boot shows no network; the setup network opens and closes on its own. */
static int test_default_off(void)
{
    CHECK(!USERAP_ENABLED_DEFAULT);
    sim_t s;
    sim_init(&s, USERAP_ENABLED_DEFAULT);
    userap_hand_event(&s.h, USERAP_EV_WINDOW_CLOSED);   /* what xouserap_start does at boot */
    drain(&s);
    CHECK(!s.user_radio && !s.portal_radio && s.starts == 0U);
    ev(&s, USERAP_EV_PORTAL_OPEN);
    CHECK(s.portal_radio && !s.user_radio);
    ev(&s, USERAP_EV_PORTAL_CLOSE);
    CHECK(!s.portal_radio && !s.user_radio && s.starts == 0U);
    window_open(&s);
    window_close(&s);
    CHECK(!s.user_radio && !s.portal_radio && s.starts == 0U);
    ev(&s, USERAP_EV_ENABLE);                             /* `userap on` still works */
    CHECK(s.user_radio);
    return 0;
}

static int test_portal_handover(void)
{
    sim_t s;
    sim_init(&s, true);
    ev(&s, USERAP_EV_PORTAL_OPEN);
    CHECK(s.portal_radio && !s.user_radio && !s.both_seen);
    CHECK(!userap_hand_admin_ap_allowed(&s.h));
    ev(&s, USERAP_EV_PORTAL_CLOSE);
    CHECK(!s.portal_radio && s.user_radio);
    /* the window ends the setup network; after the window the user AP comes back, not the setup */
    ev(&s, USERAP_EV_PORTAL_OPEN);
    window_open(&s);
    CHECK(!s.portal_radio && !s.user_radio && s.admin_radio && !s.both_seen);
    window_close(&s);
    CHECK(!s.portal_radio && s.user_radio);
    /* no setup network while the window is open */
    window_open(&s);
    ev(&s, USERAP_EV_PORTAL_OPEN);
    CHECK(!s.portal_radio && s.admin_radio);
    window_close(&s);
    CHECK(!s.portal_radio && s.user_radio);
    /* user AP off: the setup network still opens, and nothing is up after it */
    sim_init(&s, false);
    ev(&s, USERAP_EV_PORTAL_OPEN);
    CHECK(s.portal_radio && !s.user_radio);
    ev(&s, USERAP_EV_PORTAL_CLOSE);
    CHECK(!s.portal_radio && !s.user_radio);
    /* a failed start drops the request and brings the user AP back */
    sim_init(&s, true);
    userap_hand_event(&s.h, USERAP_EV_PORTAL_OPEN);
    CHECK(userap_hand_next(&s.h) == USERAP_ACT_STOP_USER);
    userap_hand_done(&s.h, USERAP_ACT_STOP_USER, true);
    s.user_radio = false;
    CHECK(userap_hand_next(&s.h) == USERAP_ACT_START_PORTAL);
    userap_hand_done(&s.h, USERAP_ACT_START_PORTAL, false);
    CHECK(!s.h.portal && !s.h.portal_up);
    drain(&s);
    CHECK(s.user_radio && !s.portal_radio);
    return 0;
}

static int test_portal_exhaustive(void)
{
    /* every sequence of 5 events from all six: never two APs up, and the end state follows the rank */
    static const userap_ev_t evs[] = { USERAP_EV_WINDOW_OPEN, USERAP_EV_WINDOW_CLOSED, USERAP_EV_ENABLE,
                                       USERAP_EV_DISABLE, USERAP_EV_PORTAL_OPEN, USERAP_EV_PORTAL_CLOSE };
    for (unsigned en = 0U; en < 2U; en++) {
        for (unsigned code = 0U; code < 7776U; code++) {
            sim_t s;
            unsigned c = code;
            sim_init(&s, en != 0U);
            for (unsigned k = 0U; k < 5U; k++) {
                const userap_ev_t e = evs[c % 6U];
                c /= 6U;
                if (e == USERAP_EV_WINDOW_OPEN) {
                    window_open(&s);
                } else if (e == USERAP_EV_WINDOW_CLOSED) {
                    window_close(&s);
                } else {
                    ev(&s, e);
                }
                CHECK(!s.both_seen);
                CHECK(s.h.window || s.portal_radio == s.h.portal);
            }
            window_close(&s);
            CHECK(s.portal_radio == s.h.portal);
            CHECK(s.user_radio == (s.h.enabled && !s.h.portal));
        }
    }
    return 0;
}

static int test_pass_and_ssid(void)
{
    char p63[64];
    char p64[65];
    uint8_t rnd[USERAP_PASS_GEN_LEN];
    char out[USERAP_PASS_GEN_LEN + 1U];
    char ssid[USERAP_SSID_BUF];
    const uint8_t mac[6] = { 0x10, 0x20, 0x30, 0x40, 0xAB, 0x0F };
    CHECK(!userap_pass_valid(NULL));
    CHECK(!userap_pass_valid("1234567"));
    CHECK(userap_pass_valid("12345678"));
    (void)memset(p63, 'x', 63U); p63[63] = '\0';
    CHECK(userap_pass_valid(p63));
    (void)memset(p64, 'x', 64U); p64[64] = '\0';
    CHECK(!userap_pass_valid(p64));
    CHECK(userap_pass_valid("pass word with spaces"));
    CHECK(!userap_pass_valid("tab\there1"));
    CHECK(!userap_pass_valid("caf\xC3\xA9" "12345"));
    (void)memset(rnd, 0x00, sizeof rnd);
    userap_pass_generate(rnd, out);
    CHECK(strcmp(out, "222222222222") == 0 && userap_pass_valid(out));
    (void)memset(rnd, 0xFF, sizeof rnd);
    userap_pass_generate(rnd, out);
    CHECK(strcmp(out, "zzzzzzzzzzzz") == 0 && userap_pass_valid(out));
    for (unsigned i = 0U; i < sizeof rnd; i++) { rnd[i] = (uint8_t)(i * 23U); }
    userap_pass_generate(rnd, out);
    CHECK(userap_pass_valid(out) && strlen(out) == USERAP_PASS_GEN_LEN);
    for (size_t i = 0U; out[i] != '\0'; i++) {
        CHECK(strchr("0Oo1lI", out[i]) == NULL);     /* no look-alike characters */
    }
    CHECK(userap_ssid(mac, ssid, sizeof ssid) == 10U && strcmp(ssid, "xover-AB0F") == 0);
    CHECK(userap_ssid(mac, ssid, 10U) == 0U);
    CHECK(userap_ssid(NULL, ssid, sizeof ssid) == 0U);
    return 0;
}

int main(void)
{
    if (test_boot_and_toggle() || test_never_both() || test_back_after_every_close_reason() ||
        test_start_failure() || test_default_off() || test_exhaustive_sequences() || test_portal_handover() ||
        test_portal_exhaustive() || test_pass_and_ssid()) {
        return 1;
    }
    printf("PASS: test_userap_plan\n");
    return 0;
}

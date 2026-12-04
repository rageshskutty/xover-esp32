/* V2-13 setup network host test (ADR 0034): when `xover-connect` opens and closes, the DNS answers
 * (and the queries that are dropped), and the scan list the page shows. */
#include <stdio.h>
#include <string.h>
#include "portal_plan.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static const uint8_t k_ip[4] = {192U, 168U, 4U, 1U};

/* ---- triggers ---- */

static int test_no_network_opens_at_boot(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    CHECK(portal_trig_tick(&t, false, false, false, 0U) == PORTAL_ACT_OPEN);
    CHECK(portal_trig_tick(&t, false, false, false, 10U) == PORTAL_ACT_NONE);
    /* closes after 5 min without a save and does not reopen by itself */
    CHECK(portal_trig_tick(&t, false, false, false, PORTAL_OPEN_MS - 1U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, false, false, false, PORTAL_OPEN_MS) == PORTAL_ACT_CLOSE);
    CHECK(!portal_trig_take_join(&t));
    CHECK(portal_trig_tick(&t, false, false, false, PORTAL_OPEN_MS * 3U) == PORTAL_ACT_NONE);
    /* the button still opens it */
    portal_trig_request(&t);
    CHECK(portal_trig_tick(&t, false, false, false, PORTAL_OPEN_MS * 3U + 1U) == PORTAL_ACT_OPEN);
    return 0;
}

/* Board finding 2026-12-04: a manual open during an outage counts as that outage's automatic open, so
 * the network does not come straight back when the manual one times out. */
static int test_manual_open_uses_up_outage(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    CHECK(portal_trig_tick(&t, true, false, false, 0U) == PORTAL_ACT_NONE);
    portal_trig_request(&t);
    CHECK(portal_trig_tick(&t, true, false, false, 1000U) == PORTAL_ACT_OPEN);
    CHECK(portal_trig_tick(&t, true, false, false, 1000U + PORTAL_OPEN_MS) == PORTAL_ACT_CLOSE);
    CHECK(portal_trig_tick(&t, true, false, false, 1000U + PORTAL_OPEN_MS + 200U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, PORTAL_OPEN_MS * 4U) == PORTAL_ACT_NONE);
    /* a join re-arms it: the next outage opens it once more */
    CHECK(portal_trig_tick(&t, true, true, false, PORTAL_OPEN_MS * 5U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, PORTAL_OPEN_MS * 6U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, PORTAL_OPEN_MS * 6U + PORTAL_UNREACH_MS) == PORTAL_ACT_OPEN);
    return 0;
}

static int test_unreachable_network(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    /* a stored network is given 2 min */
    CHECK(portal_trig_tick(&t, true, false, false, 1000U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, 1000U + PORTAL_UNREACH_MS - 1U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, 1000U + PORTAL_UNREACH_MS) == PORTAL_ACT_OPEN);
    const uint32_t closed = 1000U + PORTAL_UNREACH_MS + PORTAL_OPEN_MS;
    CHECK(portal_trig_tick(&t, true, false, false, closed) == PORTAL_ACT_CLOSE);
    /* once per outage: still down long after, no second opening */
    CHECK(portal_trig_tick(&t, true, false, false, closed + PORTAL_UNREACH_MS * 4U) == PORTAL_ACT_NONE);
    /* a join re-arms it; the next outage opens it again after 2 min */
    CHECK(portal_trig_tick(&t, true, true, false, closed + PORTAL_UNREACH_MS * 5U) == PORTAL_ACT_NONE);
    const uint32_t lost = closed + PORTAL_UNREACH_MS * 6U;
    CHECK(portal_trig_tick(&t, true, false, false, lost) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, lost + PORTAL_UNREACH_MS) == PORTAL_ACT_OPEN);
    return 0;
}

static int test_connected_never_opens_by_itself(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    for (uint32_t ms = 0U; ms < PORTAL_UNREACH_MS * 3U; ms += 1000U) {
        CHECK(portal_trig_tick(&t, true, true, false, ms) == PORTAL_ACT_NONE);
    }
    /* a short drop that comes back within 2 min does not open it */
    CHECK(portal_trig_tick(&t, true, false, false, PORTAL_UNREACH_MS * 3U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, true, false, PORTAL_UNREACH_MS * 4U - 1U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, PORTAL_UNREACH_MS * 4U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, PORTAL_UNREACH_MS * 5U - 1U) == PORTAL_ACT_NONE);
    return 0;
}

static int test_save_closes_and_joins(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    CHECK(portal_trig_tick(&t, false, false, false, 0U) == PORTAL_ACT_OPEN);
    portal_trig_saved(&t, 5000U);
    CHECK(portal_trig_tick(&t, true, false, false, 5000U + PORTAL_SAVE_CLOSE_MS - 1U) == PORTAL_ACT_NONE);
    CHECK(!portal_trig_take_join(&t));
    CHECK(portal_trig_tick(&t, true, false, false, 5000U + PORTAL_SAVE_CLOSE_MS) == PORTAL_ACT_CLOSE);
    CHECK(portal_trig_take_join(&t));
    CHECK(!portal_trig_take_join(&t)); /* one-shot */
    /* a wrong password: the outage counts from the close and the setup network comes back once */
    const uint32_t c = 5000U + PORTAL_SAVE_CLOSE_MS;
    CHECK(portal_trig_tick(&t, true, false, false, c + PORTAL_UNREACH_MS - 1U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, false, false, c + PORTAL_UNREACH_MS) == PORTAL_ACT_OPEN);
    /* a save while closed is ignored */
    portal_trig_t u;
    portal_trig_init(&u);
    portal_trig_saved(&u, 1U);
    CHECK(portal_trig_tick(&u, true, true, false, 10000U) == PORTAL_ACT_NONE);
    CHECK(!portal_trig_take_join(&u));
    return 0;
}

static int test_admin_window_wins(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    /* no automatic opening and no request while the window is open */
    portal_trig_request(&t);
    CHECK(portal_trig_tick(&t, false, false, true, 0U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, false, false, true, PORTAL_UNREACH_MS * 2U) == PORTAL_ACT_NONE);
    /* the request was dropped; the automatic opening comes once the window closed */
    CHECK(portal_trig_tick(&t, false, false, false, PORTAL_UNREACH_MS * 2U + 1U) == PORTAL_ACT_OPEN);
    /* the window opening closes it */
    CHECK(portal_trig_tick(&t, false, false, true, PORTAL_UNREACH_MS * 2U + 2U) == PORTAL_ACT_CLOSE);
    CHECK(portal_trig_tick(&t, false, false, true, PORTAL_UNREACH_MS * 2U + 3U) == PORTAL_ACT_NONE);
    return 0;
}

static int test_request_restarts_and_failure(void)
{
    portal_trig_t t;
    portal_trig_init(&t);
    portal_trig_request(&t);
    CHECK(portal_trig_tick(&t, true, true, false, 0U) == PORTAL_ACT_OPEN);
    /* a second request restarts the 5 min */
    portal_trig_request(&t);
    CHECK(portal_trig_tick(&t, true, true, false, 100000U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, true, false, PORTAL_OPEN_MS) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&t, true, true, false, 100000U + PORTAL_OPEN_MS) == PORTAL_ACT_CLOSE);
    /* a failed start: no close, no retry until a new trigger */
    portal_trig_request(&t);
    CHECK(portal_trig_tick(&t, true, true, false, 500000U) == PORTAL_ACT_OPEN);
    portal_trig_failed(&t);
    CHECK(portal_trig_tick(&t, true, true, false, 500000U + PORTAL_OPEN_MS) == PORTAL_ACT_NONE);
    /* wrap of the millisecond counter */
    portal_trig_t w;
    portal_trig_init(&w);
    portal_trig_request(&w);
    CHECK(portal_trig_tick(&w, true, true, false, UINT32_MAX - 10U) == PORTAL_ACT_OPEN);
    CHECK(portal_trig_tick(&w, true, true, false, PORTAL_OPEN_MS - 12U) == PORTAL_ACT_NONE);
    CHECK(portal_trig_tick(&w, true, true, false, PORTAL_OPEN_MS - 11U) == PORTAL_ACT_CLOSE);
    return 0;
}

/* ---- DNS ---- */

/* id 0x1234, RD, one question for name, type, class IN */
static size_t make_query(uint8_t *q, const char *name, uint16_t type)
{
    static const uint8_t hdr[PORTAL_DNS_HDR] = {0x12U, 0x34U, 0x01U, 0x00U, 0U, 1U, 0U, 0U, 0U, 0U, 0U, 0U};
    (void)memcpy(q, hdr, sizeof hdr);
    size_t n = PORTAL_DNS_HDR;
    const char *p = name;
    while (*p != '\0') {
        const char *dot = strchr(p, '.');
        const size_t len = (dot != NULL) ? (size_t)(dot - p) : strlen(p);
        q[n++] = (uint8_t)len;
        (void)memcpy(&q[n], p, len);
        n += len;
        p += len;
        if (*p == '.') {
            p++;
        }
    }
    q[n++] = 0U;
    q[n++] = (uint8_t)(type >> 8);
    q[n++] = (uint8_t)type;
    q[n++] = 0U;
    q[n++] = 1U;
    return n;
}

static int test_dns_a(void)
{
    uint8_t q[PORTAL_DNS_MAX];
    uint8_t a[PORTAL_DNS_MAX];
    const size_t qn = make_query(q, "connectivitycheck.gstatic.com", 1U);
    const size_t n = portal_dns_answer(q, qn, k_ip, a, sizeof a);
    CHECK(n == qn + 16U);
    CHECK(a[0] == 0x12U && a[1] == 0x34U);           /* same id */
    CHECK(a[2] == 0x81U && a[3] == 0x80U);           /* QR, RD kept; RA; NOERROR */
    CHECK(a[5] == 1U && a[7] == 1U && a[9] == 0U && a[11] == 0U); /* 1 question, 1 answer */
    CHECK(memcmp(&a[PORTAL_DNS_HDR], &q[PORTAL_DNS_HDR], qn - PORTAL_DNS_HDR) == 0);
    const uint8_t *r = &a[qn];
    CHECK(r[0] == 0xC0U && r[1] == 0x0CU);           /* name points at the question */
    CHECK(r[2] == 0U && r[3] == 1U && r[4] == 0U && r[5] == 1U); /* A, IN */
    CHECK(r[9] == PORTAL_DNS_TTL_S && r[11] == 4U);
    CHECK(memcmp(&r[12], k_ip, 4U) == 0);
    /* cap one byte short: dropped */
    CHECK(portal_dns_answer(q, qn, k_ip, a, n - 1U) == 0U);
    return 0;
}

static int test_dns_other_types(void)
{
    uint8_t q[PORTAL_DNS_MAX];
    uint8_t a[PORTAL_DNS_MAX];
    const size_t qn = make_query(q, "captive.apple.com", 28U); /* AAAA */
    const size_t n = portal_dns_answer(q, qn, k_ip, a, sizeof a);
    CHECK(n == qn);
    CHECK(a[2] == 0x81U && a[3] == 0x80U && a[7] == 0U);
    return 0;
}

static int test_dns_rejects(void)
{
    uint8_t q[PORTAL_DNS_MAX + 8U];
    uint8_t a[PORTAL_DNS_MAX];
    size_t qn = make_query(q, "a.b", 1U);
    CHECK(portal_dns_answer(NULL, qn, k_ip, a, sizeof a) == 0U);
    CHECK(portal_dns_answer(q, qn, NULL, a, sizeof a) == 0U);
    CHECK(portal_dns_answer(q, qn, k_ip, NULL, sizeof a) == 0U);
    CHECK(portal_dns_answer(q, PORTAL_DNS_HDR - 1U, k_ip, a, sizeof a) == 0U); /* short header */
    CHECK(portal_dns_answer(q, qn - 1U, k_ip, a, sizeof a) == 0U);             /* question cut */
    q[2] = 0x81U; /* a response */
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    q[2] = 0x09U; /* opcode 1 (inverse query) */
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    q[2] = 0x01U;
    q[5] = 2U;    /* two questions */
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    q[5] = 0U;    /* none */
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    q[5] = 1U;
    q[PORTAL_DNS_HDR] = 0xC0U; /* compression pointer in the question */
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    q[PORTAL_DNS_HDR] = 64U;   /* label longer than 63 */
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    /* a label running past the end */
    qn = make_query(q, "abc", 1U);
    q[PORTAL_DNS_HDR] = 50U;
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    /* a name longer than 255 bytes */
    char longname[320];
    (void)memset(longname, 0, sizeof longname);
    for (size_t i = 0U; i < 5U; i++) {
        (void)memset(&longname[i * 61U], 'x', 60U);
        longname[i * 61U + 60U] = '.';
    }
    longname[5U * 61U - 1U] = '\0';
    qn = make_query(q, longname, 1U);
    CHECK(portal_dns_answer(q, qn, k_ip, a, sizeof a) == 0U);
    /* longer than a UDP DNS message */
    CHECK(portal_dns_answer(q, PORTAL_DNS_MAX + 1U, k_ip, a, sizeof a) == 0U);
    return 0;
}

/* ---- scan list ---- */

static portal_ap_t ap(const char *ssid, int8_t rssi, bool open)
{
    portal_ap_t x;
    (void)memset(&x, 0, sizeof x);
    (void)strncpy(x.ssid, ssid, PORTAL_SSID_MAX);
    x.rssi = rssi;
    x.open = open;
    return x;
}

static int test_scan_merge(void)
{
    const portal_ap_t src[] = {ap("Home", -70, false), ap("", -30, true), ap("Cafe", -60, true),
                               ap("Home", -50, false), ap("Home", -80, false), ap("Far", -90, false)};
    portal_ap_t dst[PORTAL_SCAN_MAX];
    const size_t n = portal_scan_merge(src, sizeof src / sizeof src[0], dst, PORTAL_SCAN_MAX);
    CHECK(n == 3U);
    CHECK(strcmp(dst[0].ssid, "Home") == 0 && dst[0].rssi == -50);
    CHECK(strcmp(dst[1].ssid, "Cafe") == 0 && dst[1].open);
    CHECK(strcmp(dst[2].ssid, "Far") == 0);
    /* cap keeps the strongest */
    CHECK(portal_scan_merge(src, sizeof src / sizeof src[0], dst, 2U) == 2U);
    CHECK(strcmp(dst[1].ssid, "Cafe") == 0);
    CHECK(portal_scan_merge(NULL, 3U, dst, 2U) == 0U);
    CHECK(portal_scan_merge(src, 3U, NULL, 2U) == 0U);
    return 0;
}

static int test_scan_json(void)
{
    const portal_ap_t aps[] = {ap("Home \"5G\"", -50, false), ap("a\\b", -128, true)};
    char out[PORTAL_SCAN_JSON];
    const size_t n = portal_scan_json(aps, 2U, out, sizeof out);
    static const char want[] = "{\"aps\":[{\"ssid\":\"Home \\\"5G\\\"\",\"rssi\":-50,\"open\":false},"
                               "{\"ssid\":\"a\\\\b\",\"rssi\":-128,\"open\":true}]}";
    CHECK(n == strlen(want));
    CHECK(strcmp(out, want) == 0);
    CHECK(portal_scan_json(aps, 0U, out, sizeof out) == strlen("{\"aps\":[]}"));
    CHECK(strcmp(out, "{\"aps\":[]}") == 0);
    /* too small: 0, and nothing half-written is reported */
    CHECK(portal_scan_json(aps, 2U, out, strlen(want)) == 0U);
    CHECK(portal_scan_json(NULL, 2U, out, sizeof out) == 0U);
    /* control bytes are escaped; the worst case of PORTAL_SCAN_MAX entries fits the buffer */
    portal_ap_t worst[PORTAL_SCAN_MAX];
    for (size_t i = 0U; i < PORTAL_SCAN_MAX; i++) {
        (void)memset(&worst[i], 0, sizeof worst[i]);
        (void)memset(worst[i].ssid, 0x01, PORTAL_SSID_MAX);
        worst[i].rssi = -128;
    }
    const size_t wn = portal_scan_json(worst, PORTAL_SCAN_MAX, out, sizeof out);
    CHECK(wn > 0U && wn < sizeof out);
    CHECK(strstr(out, "\\u0001") != NULL);
    return 0;
}

int main(void)
{
    int fails = 0;
    fails += test_no_network_opens_at_boot();
    fails += test_unreachable_network();
    fails += test_manual_open_uses_up_outage();
    fails += test_connected_never_opens_by_itself();
    fails += test_save_closes_and_joins();
    fails += test_admin_window_wins();
    fails += test_request_restarts_and_failure();
    fails += test_dns_a();
    fails += test_dns_other_types();
    fails += test_dns_rejects();
    fails += test_scan_merge();
    fails += test_scan_json();
    if (fails == 0) {
        printf("test_portal_plan: all passed\n");
    }
    return fails == 0 ? 0 : 1;
}

/*
 * Pure rules of the open setup network (ADR 0034, V2-13). portal_trig_t fields:
 *   armed         the automatic opening may fire: set at boot, after a join and after a save;
 *                 cleared when it fires (once per outage).
 *   open          the plan wants the setup network up.
 *   request       button or console asked; served at the next tick unless the admin window is open.
 *   saved         a network was stored through the page while open; it closes PORTAL_SAVE_CLOSE_MS later.
 *   down_valid    down_ms is the start of the current outage (station not connected).
 *   join_pending  closed after a save: the glue joins the stored network (portal_trig_take_join).
 */
#include "portal_plan.h"

#include <string.h>

#define DNS_FLAG_QR       0x80U  /* byte 2 */
#define DNS_OPCODE_MASK   0x78U  /* byte 2 */
#define DNS_FLAG_RD       0x01U  /* byte 2 */
#define DNS_FLAG_RA       0x80U  /* byte 3 */
#define DNS_LABEL_MAX     63U
#define DNS_LABEL_PTR     0xC0U
#define DNS_TYPE_A        1U
#define DNS_CLASS_IN      1U
#define DNS_QTAIL         4U     /* type and class after the name */
#define DNS_RR_LEN        16U    /* pointer 2, type 2, class 2, ttl 4, length 2, address 4 */
#define DNS_NAME_PTR_HI   0xC0U
#define DNS_NAME_PTR_LO   0x0CU  /* the question name right after the header */
#define DNS_IPV4_LEN      4U
#define BYTE_SHIFT        8U
#define BYTE_MASK         0xFFU
#define CTRL_MAX          0x20U
#define HEX_DIGITS        "0123456789abcdef"
#define NIBBLE            4U
#define NIBBLE_MASK       0x0FU
#define RSSI_TXT          8U     /* "-128" and NUL fits */
#define DEC_BASE          10

static bool elapsed(uint32_t now_ms, uint32_t since_ms, uint32_t span_ms)
{
    return (uint32_t)(now_ms - since_ms) >= span_ms;
}

void portal_trig_init(portal_trig_t *t)
{
    (void)memset(t, 0, sizeof *t);
    t->armed = true;
}

void portal_trig_request(portal_trig_t *t)
{
    t->request = true;
}

void portal_trig_saved(portal_trig_t *t, uint32_t now_ms)
{
    if (t->open) {
        t->saved = true;
        t->saved_ms = now_ms;
    }
}

void portal_trig_failed(portal_trig_t *t)
{
    t->open = false;
    t->saved = false;
}

static portal_act_t close_now(portal_trig_t *t, uint32_t now_ms)
{
    t->open = false;
    if (t->saved) {
        /* a wrong password shows as an outage counted from now: the setup network comes back once */
        t->saved = false;
        t->join_pending = true;
        t->armed = true;
        t->down_valid = true;
        t->down_ms = now_ms;
    }
    return PORTAL_ACT_CLOSE;
}

portal_act_t portal_trig_tick(portal_trig_t *t, bool configured, bool connected, bool window_open, uint32_t now_ms)
{
    if (connected) {
        t->down_valid = false;
        t->armed = true;
    } else if (!t->down_valid) {
        t->down_valid = true;
        t->down_ms = now_ms;
    }
    if (window_open) {
        t->request = false;
        return t->open ? close_now(t, now_ms) : PORTAL_ACT_NONE;
    }
    if (t->open) {
        if (t->request) {
            t->request = false;
            t->opened_ms = now_ms;
        }
        if ((t->saved && elapsed(now_ms, t->saved_ms, PORTAL_SAVE_CLOSE_MS)) ||
            elapsed(now_ms, t->opened_ms, PORTAL_OPEN_MS)) {
            return close_now(t, now_ms);
        }
        return PORTAL_ACT_NONE;
    }
    const bool automatic = t->armed && !connected &&
                           (!configured || elapsed(now_ms, t->down_ms, PORTAL_UNREACH_MS));
    if (t->request || automatic) {
        t->armed = false; /* any open uses up this outage's automatic open (a manual one too) */
        t->request = false;
        t->open = true;
        t->saved = false;
        t->opened_ms = now_ms;
        return PORTAL_ACT_OPEN;
    }
    return PORTAL_ACT_NONE;
}

bool portal_trig_take_join(portal_trig_t *t)
{
    const bool j = t->join_pending;
    t->join_pending = false;
    return j;
}

/* ---- DNS ---- */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << BYTE_SHIFT) | p[1]);
}

/* Length of the question name in wire format (labels and the final zero), or 0 if malformed. */
static size_t name_len(const uint8_t *q, size_t at, size_t qlen)
{
    size_t i = at;
    while (i < qlen) {
        const uint8_t l = q[i];
        if (l == 0U) {
            const size_t n = i + 1U - at;
            return (n <= PORTAL_DNS_NAME_MAX) ? n : 0U;
        }
        if ((l & DNS_LABEL_PTR) != 0U || l > DNS_LABEL_MAX) {
            return 0U;
        }
        i += (size_t)l + 1U;
        if (i - at > PORTAL_DNS_NAME_MAX) {
            return 0U;
        }
    }
    return 0U;
}

size_t portal_dns_answer(const uint8_t *q, size_t qlen, const uint8_t ip[4], uint8_t *out, size_t cap)
{
    if (q == NULL || ip == NULL || out == NULL || qlen < PORTAL_DNS_HDR || qlen > PORTAL_DNS_MAX) {
        return 0U;
    }
    if ((q[2] & (DNS_FLAG_QR | DNS_OPCODE_MASK)) != 0U || rd16(&q[4]) != 1U) {
        return 0U;
    }
    const size_t nl = name_len(q, PORTAL_DNS_HDR, qlen);
    if (nl == 0U || PORTAL_DNS_HDR + nl + DNS_QTAIL > qlen) {
        return 0U;
    }
    const size_t qend = PORTAL_DNS_HDR + nl + DNS_QTAIL;
    const uint16_t type = rd16(&q[PORTAL_DNS_HDR + nl]);
    const uint16_t klass = rd16(&q[PORTAL_DNS_HDR + nl + 2U]);
    const bool answer = (type == DNS_TYPE_A) && (klass == DNS_CLASS_IN);
    const size_t total = qend + (answer ? DNS_RR_LEN : 0U);
    if (total > cap) {
        return 0U;
    }
    (void)memcpy(out, q, qend);
    out[2] = (uint8_t)(DNS_FLAG_QR | (q[2] & DNS_FLAG_RD));
    out[3] = DNS_FLAG_RA;
    out[4] = 0U;
    out[5] = 1U;
    out[6] = 0U;
    out[7] = answer ? 1U : 0U;
    (void)memset(&out[8], 0, 4U); /* no authority, no additional records (an EDNS record is dropped) */
    if (answer) {
        uint8_t *r = &out[qend];
        r[0] = DNS_NAME_PTR_HI;
        r[1] = DNS_NAME_PTR_LO;
        r[2] = 0U;
        r[3] = DNS_TYPE_A;
        r[4] = 0U;
        r[5] = DNS_CLASS_IN;
        r[6] = 0U;
        r[7] = 0U;
        r[8] = 0U;
        r[9] = (uint8_t)PORTAL_DNS_TTL_S;
        r[10] = 0U;
        r[11] = DNS_IPV4_LEN;
        (void)memcpy(&r[12], ip, DNS_IPV4_LEN);
    }
    return total;
}

/* ---- scan list ---- */

size_t portal_scan_merge(const portal_ap_t *src, size_t n, portal_ap_t *dst, size_t cap)
{
    if (src == NULL || dst == NULL) {
        return 0U;
    }
    size_t count = 0U;
    for (size_t i = 0U; i < n; i++) {
        const portal_ap_t *s = &src[i];
        if (s->ssid[0] == '\0') {
            continue;
        }
        size_t at = count;
        for (size_t k = 0U; k < count; k++) {
            if (strncmp(dst[k].ssid, s->ssid, sizeof dst[k].ssid) == 0) {
                at = k;
                break;
            }
        }
        if (at < count) {
            if (s->rssi > dst[at].rssi) {
                dst[at] = *s;
            }
        } else if (count < cap) {
            dst[count] = *s;
            count++;
        } else if (count > 0U) {
            size_t weak = 0U;
            for (size_t k = 1U; k < count; k++) {
                if (dst[k].rssi < dst[weak].rssi) {
                    weak = k;
                }
            }
            if (s->rssi > dst[weak].rssi) {
                dst[weak] = *s;
            }
        }
    }
    /* insertion sort, strongest first; at most PORTAL_SCAN_MAX entries in practice */
    for (size_t i = 1U; i < count; i++) {
        const portal_ap_t x = dst[i];
        size_t j = i;
        while (j > 0U && dst[j - 1U].rssi < x.rssi) {
            dst[j] = dst[j - 1U];
            j--;
        }
        dst[j] = x;
    }
    return count;
}

typedef struct {
    char *out;
    size_t cap;
    size_t len;
    bool ok;
} jbuf_t;

static void put_c(jbuf_t *b, char c)
{
    if (b->len + 1U < b->cap) {
        b->out[b->len] = c;
        b->len++;
    } else {
        b->ok = false;
    }
}

static void put_s(jbuf_t *b, const char *s)
{
    for (size_t i = 0U; s[i] != '\0'; i++) {
        put_c(b, s[i]);
    }
}

static void put_ssid(jbuf_t *b, const char *s)
{
    for (size_t i = 0U; i < PORTAL_SSID_MAX && s[i] != '\0'; i++) {
        const uint8_t c = (uint8_t)s[i];
        if (c == (uint8_t)'"' || c == (uint8_t)'\\') {
            put_c(b, '\\');
            put_c(b, (char)c);
        } else if (c < CTRL_MAX) {
            put_s(b, "\\u00");
            put_c(b, HEX_DIGITS[(c >> NIBBLE) & NIBBLE_MASK]);
            put_c(b, HEX_DIGITS[c & NIBBLE_MASK]);
        } else {
            put_c(b, (char)c);
        }
    }
}

static void put_rssi(jbuf_t *b, int8_t rssi)
{
    char txt[RSSI_TXT];
    int v = (int)rssi;
    size_t n = 0U;
    const bool neg = v < 0;
    if (neg) {
        v = -v;
    }
    do {
        txt[n] = (char)('0' + (v % DEC_BASE));
        n++;
        v /= DEC_BASE;
    } while (v > 0 && n < sizeof txt);
    if (neg) {
        put_c(b, '-');
    }
    while (n > 0U) {
        n--;
        put_c(b, txt[n]);
    }
}

size_t portal_scan_json(const portal_ap_t *aps, size_t n, char *out, size_t cap)
{
    if (aps == NULL || out == NULL || cap == 0U) {
        return 0U;
    }
    jbuf_t b = {.out = out, .cap = cap, .len = 0U, .ok = true};
    put_s(&b, "{\"aps\":[");
    for (size_t i = 0U; i < n && b.ok; i++) {
        if (i > 0U) {
            put_c(&b, ',');
        }
        put_s(&b, "{\"ssid\":\"");
        put_ssid(&b, aps[i].ssid);
        put_s(&b, "\",\"rssi\":");
        put_rssi(&b, aps[i].rssi);
        put_s(&b, aps[i].open ? ",\"open\":true}" : ",\"open\":false}");
    }
    put_s(&b, "]}");
    if (!b.ok) {
        out[0] = '\0';
        return 0U;
    }
    out[b.len] = '\0';
    return b.len;
}

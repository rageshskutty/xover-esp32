#ifndef PORTAL_PLAN_H
#define PORTAL_PLAN_H

/*
 * Pure rules of the open setup network `xover-connect` (ADR 0034, V2-13). No ESP-IDF include, no
 * allocation, no logging. Time is a free-running millisecond counter; unsigned differences make a
 * uint32_t wrap harmless.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PORTAL_SSID          "xover-connect"
#define PORTAL_MAX_STATIONS  1U
#define PORTAL_OPEN_MS       300000U /* closes 5 min after it opened */
#define PORTAL_UNREACH_MS    120000U /* a stored network not joined for 2 min opens it (once per outage) */
#define PORTAL_SAVE_CLOSE_MS 3000U   /* closes 3 s after a save, so the answer reaches the phone */

/* ---- When the setup network opens and closes ---- */
typedef enum { PORTAL_ACT_NONE = 0, PORTAL_ACT_OPEN, PORTAL_ACT_CLOSE } portal_act_t;

/* Fields are documented in portal_plan.c. */
typedef struct {
    bool armed;        /* the automatic opening may fire */
    bool open;         /* the plan wants the setup network up */
    bool request;      /* button or console asked for it */
    bool saved;        /* a network was stored through the page */
    bool down_valid;   /* down_ms holds the start of the current outage */
    bool join_pending; /* closed after a save: the glue joins the stored network (take_join) */
    uint32_t down_ms;
    uint32_t opened_ms;
    uint32_t saved_ms;
} portal_trig_t;

void portal_trig_init(portal_trig_t *t);
/* Button or console: open now (or restart the 5 min), unless the admin window is open at the next tick. */
void portal_trig_request(portal_trig_t *t);
/* A network was stored through the page while the setup network was up. Ignored when it is not. */
void portal_trig_saved(portal_trig_t *t, uint32_t now_ms);
/* The glue could not bring the setup network up: forget the open state (no retry until a new trigger). */
void portal_trig_failed(portal_trig_t *t);
/* One step. configured: a home network is stored; connected: the station has an address;
 * window_open: the admin window owns the soft-AP. Returns at most one action. */
portal_act_t portal_trig_tick(portal_trig_t *t, bool configured, bool connected, bool window_open, uint32_t now_ms);
/* True once after a close that followed a save: the glue joins the stored network now. */
bool portal_trig_take_join(portal_trig_t *t);

/* ---- DNS: every A query gets the setup address ---- */
#define PORTAL_DNS_MAX       512U /* UDP DNS message limit without EDNS */
#define PORTAL_DNS_HDR       12U
#define PORTAL_DNS_NAME_MAX  255U
#define PORTAL_DNS_TTL_S     60U

/* Builds the answer to one standard query (QR 0, opcode 0, exactly one question, no compression
 * in the question). Type A, class IN: one A record with ip (4 bytes, network order). Any other type:
 * NOERROR with no answer. Returns the answer length, or 0 when the query must be dropped (malformed,
 * a response, another opcode, more or fewer than one question, too long, cap too small). */
size_t portal_dns_answer(const uint8_t *q, size_t qlen, const uint8_t ip[4], uint8_t *out, size_t cap);

/* ---- Networks found by the scan at open ---- */
#define PORTAL_SSID_MAX   32U
#define PORTAL_SCAN_MAX   16U  /* networks kept for the page */
#define PORTAL_SCAN_JSON  4096U /* fits the worst case: PORTAL_SCAN_MAX names of 32 control bytes (about 3.7 KB) */

typedef struct {
    char ssid[PORTAL_SSID_MAX + 1U]; /* NUL terminated; empty means hidden */
    int8_t rssi;
    bool open;                        /* no password needed */
} portal_ap_t;

/* Drops hidden networks, keeps the strongest entry of each name, sorts by signal (strongest first)
 * and keeps at most cap entries in dst. Returns the count. src and dst must not overlap. */
size_t portal_scan_merge(const portal_ap_t *src, size_t n, portal_ap_t *dst, size_t cap);
/* {"aps":[{"ssid":"...","rssi":-50,"open":false},...]} with JSON escaping of the names (quote,
 * backslash, control bytes as \u00XX; other bytes as they are). Returns the length (NUL written),
 * or 0 when cap is too small or an argument is NULL. */
size_t portal_scan_json(const portal_ap_t *aps, size_t n, char *out, size_t cap);

#endif /* PORTAL_PLAN_H */

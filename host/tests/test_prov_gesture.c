/* V2-01 PROV-GESTURE: provisioning button gesture (ADR 0027 decision 1). */
#include <stdint.h>
#include <stdio.h>

#include "admin_window.h"
#include "prov_gesture.h"

static int g_fail;

#define CHECK(cond) do { if (!(cond)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define STEP_MS 10U /* button poll period used by the glue */

typedef struct {
    adminwin_t aw;
    prov_gesture_t pg;
    uint32_t now;
    unsigned events;
    unsigned opened; /* admin window open transitions */
    unsigned portals; /* setup network requests (ADR 0034) */
} rig_t;

/* One glue poll: gesture first, then the admin machine with the consumed press hidden. */
static void poll(rig_t *r, bool pressed)
{
    prov_gesture_sample(&r->pg, pressed, adminwin_is_open(&r->aw), r->now);
    const bool was_open = adminwin_is_open(&r->aw);
    adminwin_button(&r->aw, pressed && !prov_gesture_consumed(&r->pg), r->now);
    if (!was_open && adminwin_is_open(&r->aw)) {
        r->opened++;
    }
    if (prov_gesture_take_event(&r->pg)) {
        r->events++;
    }
    if (prov_gesture_take_portal(&r->pg)) {
        r->portals++;
    }
    r->now += STEP_MS;
}

static void run(rig_t *r, bool pressed, uint32_t ms)
{
    for (uint32_t t = 0U; t < ms; t += STEP_MS) {
        poll(r, pressed);
    }
}

static void rig_init(rig_t *r, uint32_t start)
{
    const adminwin_cfg_t cfg = adminwin_default_cfg(ADMINWIN_CONNECT_DEFAULT_MS);
    CHECK(adminwin_init(&r->aw, &cfg) == ADMINWIN_OK);
    prov_gesture_init(&r->pg);
    r->now = start;
    r->events = 0U;
    r->opened = 0U;
    r->portals = 0U;
    adminwin_boot_finished(&r->aw, r->now);
    run(r, false, 100U); /* button released after boot */
}

static void test_full_gesture(uint32_t start)
{
    rig_t r;
    rig_init(&r, start);
    run(&r, true, 2100U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_ARMED);
    run(&r, false, 500U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_ARMED);
    run(&r, true, 1000U);
    CHECK(r.events == 0U);
    run(&r, true, 1100U);
    CHECK(r.events == 1U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_STEADY);
    run(&r, true, 4000U); /* keep holding: once only */
    CHECK(r.events == 1U);
    run(&r, false, 200U);
    run(&r, true, 100U);
    CHECK(r.events == 1U);
    CHECK(r.opened == 0U);
}

static void test_first_hold_short(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 1900U);
    run(&r, false, 200U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_OFF);
    run(&r, true, 2500U);
    CHECK(r.events == 0U);
    CHECK(r.opened == 0U);
}

static void test_first_hold_five_seconds(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 2500U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_ARMED);
    run(&r, true, 2600U);
    CHECK(r.opened == 1U);
    CHECK(adminwin_is_open(&r.aw));
    run(&r, false, 500U);
    run(&r, true, 2500U); /* window open: no gesture, nothing fires */
    run(&r, false, 500U);
    CHECK(r.events == 0U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_OFF);
}

static void test_no_second_press(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 2100U);
    run(&r, false, 2900U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_ARMED);
    run(&r, false, 200U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_OFF);
    run(&r, true, 2500U); /* a late press is a fresh first press, not the second */
    CHECK(r.events == 0U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_ARMED);
}

static void test_second_hold_short(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 2100U);
    run(&r, false, 500U);
    run(&r, true, 1900U);
    run(&r, false, 300U);
    CHECK(r.events == 0U);
    CHECK(prov_gesture_led(&r.pg, r.now) == PROV_GESTURE_LED_OFF);
    CHECK(!prov_gesture_consumed(&r.pg));
}

static void test_second_press_never_admin(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 2100U);
    run(&r, false, 500U);
    run(&r, true, 6000U);
    CHECK(r.events == 1U);
    CHECK(r.opened == 0U);
    CHECK(!adminwin_is_open(&r.aw));
    run(&r, false, 100U);
    CHECK(!prov_gesture_consumed(&r.pg));
}

static void test_admin_after_cancel(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 2100U);
    run(&r, false, 500U);
    run(&r, true, 500U); /* second press too short: cancel */
    run(&r, false, 300U);
    run(&r, true, 5100U);
    CHECK(r.opened == 1U);
    CHECK(r.events == 0U);
}

static void test_wrap(void)
{
    test_full_gesture(UINT32_MAX - 3000U);
    test_full_gesture(UINT32_MAX - 100U);
    rig_t r;
    rig_init(&r, UINT32_MAX - 5000U);
    run(&r, true, 5100U);
    CHECK(r.opened == 1U);
    CHECK(r.events == 0U);
}

/* Same sampling rules as admin_window.c: a hold from reset is ignored; no
 * extra filter, the first pressed sample is the edge. */
static void test_debounce_like_admin(void)
{
    rig_t r;
    const adminwin_cfg_t cfg = adminwin_default_cfg(ADMINWIN_CONNECT_DEFAULT_MS);
    CHECK(adminwin_init(&r.aw, &cfg) == ADMINWIN_OK);
    prov_gesture_init(&r.pg);
    r.now = 0U;
    r.events = 0U;
    r.opened = 0U;
    r.portals = 0U;
    adminwin_boot_finished(&r.aw, 0U);
    run(&r, true, 2100U); /* held from reset: never counts */
    run(&r, false, 500U);
    run(&r, true, 2100U);
    CHECK(r.events == 0U);
    run(&r, false, 4000U);
    /* The edge is the first pressed sample: the second hold needs 2000 ms from it. */
    run(&r, true, 2100U);
    run(&r, false, 500U);
    run(&r, true, 2000U);         /* samples at +0 .. +1990 ms */
    CHECK(r.events == 0U);
    run(&r, true, STEP_MS);         /* sample at +2000 ms */
    CHECK(r.events == 1U);
}

/* ADR 0034: hold 2 s, release, no second press for 3 s -> one setup request, no admin window,
 * no provisioning event. Every other path asks for no setup network. */
static void test_portal_request(void)
{
    rig_t r;
    rig_init(&r, 1000U);
    run(&r, true, 2100U);
    run(&r, false, PROV_GESTURE_GAP_MS - 100U);
    CHECK(r.portals == 0U);
    run(&r, false, 200U);
    CHECK(r.portals == 1U && r.events == 0U && r.opened == 0U);
    run(&r, false, 10000U);
    CHECK(r.portals == 1U); /* one-shot */
    /* the full provisioning gesture asks for no setup network */
    run(&r, true, 2100U);
    run(&r, false, 500U);
    run(&r, true, 2100U);
    run(&r, false, 5000U);
    CHECK(r.events == 1U && r.portals == 1U);
    /* a short press, and the 5 s admin hold, ask for none either */
    run(&r, true, 500U);
    run(&r, false, 5000U);
    run(&r, true, 5100U);
    run(&r, false, 5000U);
    CHECK(r.portals == 1U && r.opened == 1U);
    CHECK(!prov_gesture_take_portal(NULL));
}

int main(void)
{
    test_full_gesture(1000U);
    test_first_hold_short();
    test_first_hold_five_seconds();
    test_no_second_press();
    test_second_hold_short();
    test_second_press_never_admin();
    test_admin_after_cancel();
    test_wrap();
    test_debounce_like_admin();
    test_portal_request();
    CHECK(prov_gesture_led_level(PROV_GESTURE_LED_STEADY, 12345U));
    CHECK(prov_gesture_led_level(PROV_GESTURE_LED_ARMED, 50U));
    CHECK(!prov_gesture_led_level(PROV_GESTURE_LED_ARMED, 150U));
    CHECK(prov_gesture_led_level(PROV_GESTURE_LED_ARMED, 250U));
    CHECK(!prov_gesture_led_level(PROV_GESTURE_LED_ARMED, 700U));
    CHECK(!prov_gesture_led_level(PROV_GESTURE_LED_OFF, 0U));
    /* ADR 0034 status LED: fast blink in setup (it wins over connected), steady when connected, else off */
    CHECK(prov_gesture_status_level(true, false, 0U));
    CHECK(!prov_gesture_status_level(true, true, PROV_GESTURE_SETUP_BLINK_MS));
    CHECK(prov_gesture_status_level(true, true, 2U * PROV_GESTURE_SETUP_BLINK_MS));
    CHECK(prov_gesture_status_level(false, true, PROV_GESTURE_SETUP_BLINK_MS));
    CHECK(!prov_gesture_status_level(false, false, 0U));
    if (g_fail != 0) {
        printf("test_prov_gesture: %d failure(s)\n", g_fail);
        return 1;
    }
    printf("test_prov_gesture: all passed\n");
    return 0;
}

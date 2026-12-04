/*
 * Provisioning button gesture (ADR 0027 decision 1). Core 0.
 *
 * Fields of prov_gesture_t:
 *   btn_down  last sample; init assumes "held" like admin_window.c, so a hold
 *             from reset is ignored until it is released.
 *   consumed  the current press is the gesture's second press.
 *   fired     the event was raised for the current press (steady LED).
 *   since_ms  press edge, or the release edge while in GAP.
 * The press edge is the first pressed sample, as in admin_window.c (the glue
 * polls every 10 ms and no extra filter is applied).
 */
#include "prov_gesture.h"

#include "admin_window.h"

static bool elapsed(uint32_t now_ms, uint32_t since_ms, uint32_t span_ms)
{
    return (uint32_t)(now_ms - since_ms) >= span_ms;
}

void prov_gesture_init(prov_gesture_t *g)
{
    if (g == NULL) {
        return;
    }
    const prov_gesture_t fresh = {
        .state = PROV_GESTURE_IDLE,
        .btn_down = true,
    };
    *g = fresh;
}

static void cancel(prov_gesture_t *g, bool pressed)
{
    g->state = pressed ? PROV_GESTURE_WAIT_RELEASE : PROV_GESTURE_IDLE;
    g->consumed = false;
    g->fired = false;
}

void prov_gesture_sample(prov_gesture_t *g, bool pressed, bool window_open, uint32_t now_ms)
{
    if (g == NULL) {
        return;
    }
    const bool edge = pressed && !g->btn_down;
    g->btn_down = pressed;

    if (window_open) {
        g->event = false;
        g->portal = false;
        cancel(g, pressed);
        return;
    }
    if (g->state == PROV_GESTURE_GAP && elapsed(now_ms, g->since_ms, PROV_GESTURE_GAP_MS)) {
        cancel(g, pressed);
        g->state = PROV_GESTURE_IDLE; /* a press now is a fresh first press */
        g->portal = true;             /* no second press: the setup network (ADR 0034) */
    }

    switch (g->state) {
    case PROV_GESTURE_IDLE:
        if (edge) {
            g->state = PROV_GESTURE_FIRST_DOWN;
            g->since_ms = now_ms;
        }
        break;
    case PROV_GESTURE_FIRST_DOWN:
        if (!pressed) {
            if (elapsed(now_ms, g->since_ms, PROV_GESTURE_HOLD_MS)) {
                g->state = PROV_GESTURE_GAP;
                g->since_ms = now_ms;
            } else {
                cancel(g, false);
            }
        } else if (elapsed(now_ms, g->since_ms, ADMINWIN_HOLD_MS)) {
            cancel(g, true); /* the admin hold: never the gesture */
        }
        break;
    case PROV_GESTURE_GAP:
        if (edge) {
            g->state = PROV_GESTURE_SECOND_DOWN;
            g->consumed = true;
            g->since_ms = now_ms;
        }
        break;
    case PROV_GESTURE_SECOND_DOWN:
        if (!pressed) {
            g->consumed = false;
            g->fired = false;
            g->state = PROV_GESTURE_IDLE;
        } else if (!g->fired && elapsed(now_ms, g->since_ms, PROV_GESTURE_HOLD_MS)) {
            g->fired = true;
            g->event = true;
        }
        break;
    case PROV_GESTURE_WAIT_RELEASE:
    default:
        if (!pressed) {
            g->state = PROV_GESTURE_IDLE;
        }
        break;
    }
}

bool prov_gesture_consumed(const prov_gesture_t *g)
{
    return g != NULL && g->consumed;
}

bool prov_gesture_take_event(prov_gesture_t *g)
{
    if (g == NULL || !g->event) {
        return false;
    }
    g->event = false;
    return true;
}

bool prov_gesture_status_level(bool setup_up, bool sta_connected, uint32_t now_ms)
{
    if (setup_up) {
        return ((now_ms / PROV_GESTURE_SETUP_BLINK_MS) % 2U) == 0U;
    }
    return sta_connected;
}

bool prov_gesture_take_portal(prov_gesture_t *g)
{
    if (g == NULL || !g->portal) {
        return false;
    }
    g->portal = false;
    return true;
}

prov_gesture_led_t prov_gesture_led(const prov_gesture_t *g, uint32_t now_ms)
{
    if (g == NULL) {
        return PROV_GESTURE_LED_OFF;
    }
    switch (g->state) {
    case PROV_GESTURE_GAP:
        return PROV_GESTURE_LED_ARMED;
    case PROV_GESTURE_FIRST_DOWN:
        return (elapsed(now_ms, g->since_ms, PROV_GESTURE_HOLD_MS) &&
                !elapsed(now_ms, g->since_ms, ADMINWIN_HOLD_MS))
                   ? PROV_GESTURE_LED_ARMED
                   : PROV_GESTURE_LED_OFF;
    case PROV_GESTURE_SECOND_DOWN:
        return g->fired ? PROV_GESTURE_LED_STEADY : PROV_GESTURE_LED_ARMED;
    case PROV_GESTURE_IDLE:
    case PROV_GESTURE_WAIT_RELEASE:
    default:
        return PROV_GESTURE_LED_OFF;
    }
}

bool prov_gesture_led_level(prov_gesture_led_t pattern, uint32_t elapsed_ms)
{
    switch (pattern) {
    case PROV_GESTURE_LED_STEADY:
        return true;
    case PROV_GESTURE_LED_ARMED: {
        const uint32_t p = elapsed_ms % PROV_GESTURE_LED_PERIOD_MS;
        const uint32_t second = PROV_GESTURE_LED_BLINK_MS + PROV_GESTURE_LED_GAP_MS;
        return p < PROV_GESTURE_LED_BLINK_MS ||
               (p >= second && p < second + PROV_GESTURE_LED_BLINK_MS);
    }
    case PROV_GESTURE_LED_OFF:
    default:
        return false;
    }
}

#ifndef PROV_GESTURE_H
#define PROV_GESTURE_H

/*
 * Provisioning button gesture (ADR 0027 decision 1). Pure C, no ESP-IDF.
 *
 * Hold the button 2 s and release before 5 s (LED: double blink, armed);
 * within 3 s press and hold again for 2 s (LED steady, one-shot event).
 * Anything else cancels. If no second press comes within the 3 s, the
 * setup network is requested instead (ADR 0034, prov_gesture_take_portal).
 * A first hold that reaches ADMINWIN_HOLD_MS is the
 * admin hold and never fires the gesture. The second press belongs to the
 * gesture: prov_gesture_consumed() is true for it, and the glue must feed
 * adminwin_button() with (pressed && !consumed) so it can never start an
 * admin hold. The gesture runs only while the admin window is closed.
 *
 * Call order per poll: prov_gesture_sample() first, then adminwin_button().
 * Time is a free-running millisecond counter; unsigned differences make a
 * uint32_t wrap harmless. Not thread safe: one owner task.
 */

#include <stdbool.h>
#include <stdint.h>

#define PROV_GESTURE_HOLD_MS 2000U /* each of the two holds */
#define PROV_GESTURE_GAP_MS  3000U /* release to second press */

/* LED patterns: armed is a double blink, distinct from the admin 5 Hz / 1 Hz. */
#define PROV_GESTURE_LED_PERIOD_MS 1200U
#define PROV_GESTURE_LED_BLINK_MS  100U  /* two 100 ms blinks 100 ms apart, then dark */
#define PROV_GESTURE_LED_GAP_MS    100U

typedef enum {
    PROV_GESTURE_LED_OFF = 0,
    PROV_GESTURE_LED_ARMED,
    PROV_GESTURE_LED_STEADY
} prov_gesture_led_t;

typedef enum {
    PROV_GESTURE_IDLE = 0,
    PROV_GESTURE_FIRST_DOWN,  /* first press held */
    PROV_GESTURE_GAP,         /* first hold done, waiting for the second press */
    PROV_GESTURE_SECOND_DOWN, /* second press held (consumed) */
    PROV_GESTURE_WAIT_RELEASE /* nothing more to do until the button is released */
} prov_gesture_state_t;

/* Fields are documented in prov_gesture.c. */
typedef struct {
    prov_gesture_state_t state;
    bool btn_down;
    bool consumed;
    bool fired;       /* the event was raised for the current press */
    bool event;       /* one-shot, cleared by prov_gesture_take_event */
    bool portal;      /* one-shot, cleared by prov_gesture_take_portal (ADR 0034) */
    uint32_t since_ms; /* press edge (FIRST_DOWN, SECOND_DOWN) or release (GAP) */
} prov_gesture_t;

/* Starts idle with the button assumed held: a release must be seen first. */
void prov_gesture_init(prov_gesture_t *g);

/* One button sample (pressed = active level) and the admin window state. */
void prov_gesture_sample(prov_gesture_t *g, bool pressed, bool window_open, uint32_t now_ms);

/* True while the current press belongs to the gesture (hide it from adminwin). */
bool prov_gesture_consumed(const prov_gesture_t *g);

/* True once after the gesture completed; clears the event. */
bool prov_gesture_take_event(prov_gesture_t *g);

/* True once after a first hold whose 3 s wait ended without a second press: open the setup network
 * (ADR 0034). Clears the request. */
bool prov_gesture_take_portal(prov_gesture_t *g);

prov_gesture_led_t prov_gesture_led(const prov_gesture_t *g, uint32_t now_ms);

/* LED level (true = lit) of a pattern at a time since the pattern started. */
bool prov_gesture_led_level(prov_gesture_led_t pattern, uint32_t elapsed_ms);

/* Status LED when no admin or gesture pattern shows (ADR 0034): fast blink (PROV_GESTURE_SETUP_BLINK_MS on,
 * the same off) while the setup network is up, steady while the station is connected, else off. */
#define PROV_GESTURE_SETUP_BLINK_MS 250U
bool prov_gesture_status_level(bool setup_up, bool sta_connected, uint32_t now_ms);

#endif /* PROV_GESTURE_H */

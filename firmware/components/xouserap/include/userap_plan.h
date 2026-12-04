#ifndef USERAP_PLAN_H
#define USERAP_PLAN_H

/*
 * Pure rules of the user access point (ADR 0028 decision 4, V2-06): the hand-over with the admin
 * window on the single soft-AP, the passphrase rules and the SSID. No ESP-IDF include.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USERAP_PASS_MIN      8U    /* WPA2-PSK passphrase, 8..63 printable ASCII characters */
#define USERAP_PASS_MAX      63U
#define USERAP_PASS_GEN_LEN  12U   /* generated passphrase: 12 characters of 5 bits each */
#define USERAP_SSID_BUF      11U   /* "xover-XXXX" and NUL */
/* The WPA2 user AP is off until `userap on` (ADR 0028 amendment V2-27): by default the only network
 * the device shows is the setup network `xover-connect` (ADR 0034), when it is due. */
#define USERAP_ENABLED_DEFAULT false

/* The ESP32-S3 has one soft-AP, so the user AP, the setup network (ADR 0034) and the admin AP are
 * never up together. Rank: admin window, then the setup network, then the user AP. Events come from
 * adminwin (the window opens or closes, around its own AP start and stop), from the console
 * (`userap on|off`) and from the setup triggers (portal_plan). The glue repeats userap_hand_next until
 * it returns NONE and performs each action. The admin AP may be started only while
 * userap_hand_admin_ap_allowed() holds. */
typedef enum { USERAP_EV_WINDOW_OPEN = 0, USERAP_EV_WINDOW_CLOSED, USERAP_EV_ENABLE, USERAP_EV_DISABLE,
               USERAP_EV_PORTAL_OPEN, USERAP_EV_PORTAL_CLOSE } userap_ev_t;
typedef enum { USERAP_ACT_NONE = 0, USERAP_ACT_STOP_USER, USERAP_ACT_START_USER, USERAP_ACT_STOP_PORTAL,
               USERAP_ACT_START_PORTAL } userap_act_t;

typedef struct {
    bool enabled;   /* `userap on` */
    bool window;    /* the admin window is open: the admin AP is requested */
    bool user_up;   /* the user AP is running */
    bool portal;    /* the setup network is requested (cleared when the window opens or its start fails) */
    bool portal_up; /* the setup network is running */
} userap_hand_t;

void userap_hand_init(userap_hand_t *h, bool enabled);
void userap_hand_event(userap_hand_t *h, userap_ev_t ev);
/* Stops come first: STOP_USER while the user AP is up and the window is open, it is disabled or the
 * setup network is requested; STOP_PORTAL while the setup network is up and the window is open or it
 * is no longer requested. Then START_PORTAL when requested and everything is down, else START_USER
 * when enabled and everything is down; else NONE. No START while the window is open. */
userap_act_t userap_hand_next(const userap_hand_t *h);
/* Reports the result of an action. STOP always leaves that AP down (the admin AP start reconfigures
 * the soft-AP anyway); a failed START leaves it down and is not retried until an event (a failed
 * setup start also drops the request, so the user AP comes back). */
void userap_hand_done(userap_hand_t *h, userap_act_t act, bool ok);
bool userap_hand_admin_ap_allowed(const userap_hand_t *h);   /* the user AP and the setup network are down */

bool userap_pass_valid(const char *pass);   /* 8..63 printable ASCII (0x20..0x7E) */
/* 12 characters from a 32-symbol alphabet without 0, 1, I, L, O look-alikes; each byte of rnd uses its low 5 bits. */
void userap_pass_generate(const uint8_t rnd[USERAP_PASS_GEN_LEN], char out[USERAP_PASS_GEN_LEN + 1U]);
/* "xover-XXXX": the last two bytes of the soft-AP MAC in upper-case hex (same rule as the admin AP).
 * Returns the length, 0 if cap < USERAP_SSID_BUF or an argument is NULL. */
size_t userap_ssid(const uint8_t mac[6], char *out, size_t cap);

#endif /* USERAP_PLAN_H */
